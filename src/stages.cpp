
#include "stages.hpp"
#include "protocol.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <clocale>
#include <fstream>
#include <iostream>
#include <limits>
#include <regex>
#include <string>
#include <vector>

namespace {

constexpr std::size_t MAX_SAMPLES = 100000;

bool send_error(
    int fd,
    std::uint32_t code,
    const std::string& description
) {
    std::vector<std::uint8_t> payload;

    protocol::append_u32(payload, code);
    protocol::append_string(payload, description);

    std::string error;

    if (!protocol::send_message(
            fd,
            protocol::MessageType::ERROR,
            payload,
            &error)) {
        std::cerr << "Failed to send ERROR message: "
                  << error << '\n';
        return false;
    }

    return true;
}

bool parse_numeric_token(
    const std::string& token,
    double& value
) {
    static const std::regex numeric_pattern(
        R"(^[+-]?([0-9]+(\.[0-9]*)?|\.[0-9]+)([eE][+-]?[0-9]+)?$)"
    );

    if (!std::regex_match(token, numeric_pattern)) {
        return false;
    }

    errno = 0;
    char* end = nullptr;

    value = std::strtod(token.c_str(), &end);

    if (errno == ERANGE) {
        return false;
    }

    if (end != token.c_str() + token.size()) {
        return false;
    }

    if (!std::isfinite(value)) {
        return false;
    }

    if (std::fabs(value) > 1e100) {
        return false;
    }

    return true;
}

bool parse_line(
    const std::string& line,
    std::vector<double>& values,
    std::string& error
) {
    values.clear();

    std::size_t position = 0;

    while (position < line.size()) {

        // Skip ASCII space and tab.
        while (position < line.size() &&
               (line[position] == ' ' ||
                line[position] == '\t')) {
            ++position;
        }

        if (position == line.size()) {
            break;
        }

        // Extract one token.
        std::size_t start = position;

        while (position < line.size() &&
               line[position] != ' ' &&
               line[position] != '\t') {
            ++position;
        }

        std::string token = line.substr(
            start,
            position - start
        );

        if (values.size() >= MAX_SAMPLES) {
            error = "More than 100000 samples in one line";
            return false;
        }

        double value;

        if (!parse_numeric_token(token, value)) {
            error = "Invalid numeric token: " + token;
            return false;
        }

        values.push_back(value);
    }

    return true;
}

void detect_outliers(
    const std::vector<double>& values,
    std::vector<std::uint8_t>& mask
) {
    const std::size_t n = values.size();

    mask.assign(n, 0);

    if (n < 50) {
        return;
    }

    // Sort a copy; preserve the original array.
    std::vector<double> sorted_values = values;

    std::sort(
        sorted_values.begin(),
        sorted_values.end()
    );

    const std::size_t lower_index = (n - 1) / 50;

    const std::size_t upper_index =
        (49 * (n - 1) + 49) / 50;

    const double lower_threshold =
        sorted_values[lower_index];

    const double upper_threshold =
        sorted_values[upper_index];

    for (std::size_t i = 0; i < n; ++i) {
        if (values[i] < lower_threshold ||
            values[i] > upper_threshold) {
            mask[i] = 1;
        }
    }
}

bool send_row(
    int fd,
    std::uint64_t sequence,
    const std::vector<double>& values,
    const std::vector<std::uint8_t>& mask
) {
    if (values.size() != mask.size()) {
        return false;
    }

    std::vector<std::uint8_t> payload;

    protocol::append_u64(payload, sequence);
    protocol::append_u64(
        payload,
        static_cast<std::uint64_t>(values.size())
    );

    for (double value : values) {
        protocol::append_double(payload, value);
    }

    payload.insert(
        payload.end(),
        mask.begin(),
        mask.end()
    );

    std::string error;

    if (!protocol::send_message(
            fd,
            protocol::MessageType::ROW,
            payload,
            &error)) {
        std::cerr << "Failed to send ROW: "
                  << error << '\n';
        return false;
    }

    return true;
}

} // namespace

int run_stage1(int path_read_fd, int to_stage2_fd) {

    // The input format requires the C numeric locale.
    if (std::setlocale(LC_NUMERIC, "C") == nullptr) {
        std::cerr << "Stage 1: Cannot set C numeric locale\n";
        send_error(to_stage2_fd, 1, "Cannot set C numeric locale");
        return 1;
    }

    // 1. Receive the input path.
    protocol::Message path_message;
    std::string ipc_error;

    protocol::ReceiveStatus receive_status =
        protocol::receive_message(
            path_read_fd,
            path_message,
            &ipc_error
        );

    if (receive_status != protocol::ReceiveStatus::OK) {
        std::string description =
            receive_status == protocol::ReceiveStatus::CLEAN_EOF
                ? "Unexpected EOF while receiving input path"
                : "Failed to receive input path: " + ipc_error;

        std::cerr << "Stage 1: " << description << '\n';
        send_error(to_stage2_fd, 2, description);
        return 1;
    }

    if (path_message.type != protocol::MessageType::PATH) {
        const std::string description =
            "Expected PATH message";

        std::cerr << "Stage 1: " << description << '\n';
        send_error(to_stage2_fd, 3, description);
        return 1;
    }

    std::size_t path_offset = 0;
    std::string input_path;

    if (!protocol::read_string(
            path_message.payload,
            path_offset,
            input_path) ||
        path_offset != path_message.payload.size() ||
        input_path.empty()) {

        const std::string description =
            "Invalid or empty input path";

        std::cerr << "Stage 1: " << description << '\n';
        send_error(to_stage2_fd, 4, description);
        return 1;
    }

    // 2. Open the input file.
    std::ifstream input(input_path);

    if (!input.is_open()) {
        const std::string description =
            "Cannot open input file: " + input_path;

        std::cerr << "Stage 1: " << description << '\n';
        send_error(to_stage2_fd, 5, description);
        return 1;
    }

    std::string line;
    std::uint64_t sequence = 0;
    std::uint64_t physical_line = 0;

    std::vector<double> values;
    std::vector<std::uint8_t> mask;

    // 3. Read and process the file line by line.
    while (std::getline(input, line)) {

        ++physical_line;

        std::string parse_error;

        if (!parse_line(line, values, parse_error)) {
            const std::string description =
                "Invalid input at physical line " +
                std::to_string(physical_line) +
                ": " + parse_error;

            std::cerr << "Stage 1: "
                      << description << '\n';

            send_error(to_stage2_fd, 6, description);
            return 1;
        }

        // Ignore empty and whitespace-only lines.
        if (values.empty()) {
            continue;
        }

        // 4. Detect outliers.
        detect_outliers(values, mask);

        // 5. Send the original array and its mask.
        if (!send_row(
                to_stage2_fd,
                sequence,
                values,
                mask)) {

            std::cerr << "Stage 1: Failed to send row "
                      << sequence << '\n';
            return 1;
        }

        if (sequence == std::numeric_limits<std::uint64_t>::max()) {
            const std::string description =
                "Too many input rows";

            send_error(to_stage2_fd, 7, description);
            return 1;
        }

        ++sequence;
    }

    // 6. Check file reading errors.
    if (input.bad()) {
        const std::string description =
            "I/O error while reading input file";

        std::cerr << "Stage 1: " << description << '\n';
        send_error(to_stage2_fd, 8, description);
        return 1;
    }

    // 7. Send successful termination.
    std::vector<std::uint8_t> end_payload;

    protocol::append_u64(end_payload, sequence);

    if (!protocol::send_message(
            to_stage2_fd,
            protocol::MessageType::END,
            end_payload,
            &ipc_error)) {

        std::cerr << "Stage 1: Failed to send END: "
                  << ipc_error << '\n';
        return 1;
    }

    return 0;
}

int run_stage2(int from_stage1_fd, int to_stage3_fd) {
    (void)from_stage1_fd;
    (void)to_stage3_fd;

    // TODO: Min-Max normalization.
    return 1;
}

int run_stage3(
    int from_stage2_fd,
    int to_main_fd,
    std::size_t window_size,
    unsigned worker_limit
) {
    (void)from_stage2_fd;
    (void)to_main_fd;
    (void)window_size;
    (void)worker_limit;

    // TODO: Windowing and worker management.
    return 1;
}
