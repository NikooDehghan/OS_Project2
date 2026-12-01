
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

    constexpr std::size_t MAX_SAMPLES = 100000;
    std::uint64_t processed_rows = 0;

    while (true) {

        // 1. Receive a message from Stage 1.
        protocol::Message message;
        std::string ipc_error;

        protocol::ReceiveStatus status =
            protocol::receive_message(
                from_stage1_fd,
                message,
                &ipc_error
            );

        if (status == protocol::ReceiveStatus::CLEAN_EOF) {
            send_error(
                to_stage3_fd,
                20,
                "Unexpected EOF before Stage 1 END"
            );

            std::cerr << "Stage 2: Unexpected EOF\n";
            return 1;
        }

        if (status == protocol::ReceiveStatus::ERROR) {
            const std::string description =
                "Failed to receive message: " + ipc_error;

            std::cerr << "Stage 2: " << description << '\n';

            send_error(to_stage3_fd, 21, description);
            return 1;
        }

        // 2. Forward Stage 1 errors unchanged.
        if (message.type == protocol::MessageType::ERROR) {

            std::string error;

            if (!protocol::send_message(
                    to_stage3_fd,
                    protocol::MessageType::ERROR,
                    message.payload,
                    &error)) {

                std::cerr << "Stage 2: Failed to forward ERROR: "
                          << error << '\n';
            }

            return 1;
        }

        // 3. Handle successful termination.
        if (message.type == protocol::MessageType::END) {

            std::size_t offset = 0;
            std::uint64_t row_count = 0;

        if (!protocol::read_u64(
                message.payload,
                offset,
                row_count) ||
            offset != message.payload.size() ||
            row_count != processed_rows) {
                send_error(
                    to_stage3_fd,
                    22,
                    "Invalid END message from Stage 1"
                );

                std::cerr << "Stage 2: Invalid END message\n";
                return 1;
            }

            std::string error;

            if (!protocol::send_message(
                    to_stage3_fd,
                    protocol::MessageType::END,
                    message.payload,
                    &error)) {

                std::cerr << "Stage 2: Failed to forward END: "
                          << error << '\n';

                return 1;
            }

            return 0;
        }

        // 4. Only ROW messages are accepted here.
        if (message.type != protocol::MessageType::ROW) {

            send_error(
                to_stage3_fd,
                23,
                "Unexpected message type from Stage 1"
            );

            std::cerr << "Stage 2: Unexpected message type\n";
            return 1;
        }

        // 5. Decode ROW header.
        std::size_t offset = 0;

        std::uint64_t sequence = 0;
        std::uint64_t count = 0;

        if (!protocol::read_u64(
                message.payload, offset, sequence) ||
            !protocol::read_u64(
                message.payload, offset, count)) {

            send_error(
                to_stage3_fd,
                24,
                "Invalid ROW header"
            );

            std::cerr << "Stage 2: Invalid ROW header\n";
            return 1;
        }

        if (count == 0 || count > MAX_SAMPLES) {

            send_error(
                to_stage3_fd,
                25,
                "Invalid ROW sample count"
            );

            std::cerr << "Stage 2: Invalid sample count\n";
            return 1;
        }

        const std::size_t n =
            static_cast<std::size_t>(count);

        // 6. Validate the exact payload size.
        const std::size_t expected_size =
            16 + n * sizeof(double) + n;

        if (message.payload.size() != expected_size) {

            send_error(
                to_stage3_fd,
                26,
                "Invalid ROW payload size"
            );

            std::cerr << "Stage 2: Invalid ROW payload size\n";
            return 1;
        }

        // 7. Decode original values.
        std::vector<double> values(n);

        for (std::size_t i = 0; i < n; ++i) {

            if (!protocol::read_double(
                    message.payload,
                    offset,
                    values[i])) {

                send_error(
                    to_stage3_fd,
                    27,
                    "Invalid value in ROW payload"
                );

                std::cerr << "Stage 2: Cannot decode value\n";
                return 1;
            }

            if (!std::isfinite(values[i])) {

                send_error(
                    to_stage3_fd,
                    28,
                    "Non-finite input value"
                );

                std::cerr << "Stage 2: Non-finite value\n";
                return 1;
            }
        }

        // 8. Extract and validate the original Outlier Mask.
        std::vector<std::uint8_t> mask(
            message.payload.begin() + offset,
            message.payload.end()
        );

        for (std::uint8_t flag : mask) {

            if (flag != 0 && flag != 1) {

                send_error(
                    to_stage3_fd,
                    29,
                    "Invalid Outlier Mask"
                );

                std::cerr << "Stage 2: Invalid mask value\n";
                return 1;
            }
        }

        // 9. Calculate Min and Max over ALL samples.
        const auto min_max =
            std::minmax_element(
                values.begin(),
                values.end()
            );

        const double a = *min_max.first;
        const double b = *min_max.second;

        // 10. Perform Min-Max normalization.
        std::vector<double> normalized(n);

        if (a == b) {

            std::fill(
                normalized.begin(),
                normalized.end(),
                0.0
            );

        } else {

            const double range = b - a;

            for (std::size_t i = 0; i < n; ++i) {

                double y = (values[i] - a) / range;

                if (!std::isfinite(y)) {

                    send_error(
                        to_stage3_fd,
                        30,
                        "Non-finite normalization result"
                    );

                    std::cerr
                        << "Stage 2: Non-finite result\n";

                    return 1;
                }

                // Clamp only tiny floating-point deviations.
                if (y < 0.0) {

                    if (y >= -1e-12) {
                        y = 0.0;
                    } else {

                        send_error(
                            to_stage3_fd,
                            31,
                            "Normalization result below zero"
                        );

                        std::cerr
                            << "Stage 2: Result below zero\n";

                        return 1;
                    }
                }

                if (y > 1.0) {

                    if (y <= 1.0 + 1e-12) {
                        y = 1.0;
                    } else {

                        send_error(
                            to_stage3_fd,
                            32,
                            "Normalization result above one"
                        );

                        std::cerr
                            << "Stage 2: Result above one\n";

                        return 1;
                    }
                }

                normalized[i] = y;
            }
        }

        // 11. Build the normalized ROW payload.
        std::vector<std::uint8_t> output_payload;

        protocol::append_u64(
            output_payload,
            sequence
        );

        protocol::append_u64(
            output_payload,
            count
        );

        for (double value : normalized) {
            protocol::append_double(
                output_payload,
                value
            );
        }

        // Preserve the original mask without modification.
        output_payload.insert(
            output_payload.end(),
            mask.begin(),
            mask.end()
        );

        // 12. Send normalized ROW to Stage 3.
        std::string error;

        if (!protocol::send_message(
                to_stage3_fd,
                protocol::MessageType::ROW,
                output_payload,
                &error)) {

            std::cerr
                << "Stage 2: Failed to send ROW: "
                << error << '\n';

            return 1;
        }

        // Count only successfully transmitted rows.
        ++processed_rows;
    }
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
