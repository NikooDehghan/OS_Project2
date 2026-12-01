
#include "protocol.hpp"

#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <cmath>
#include <limits>
#include <type_traits>

namespace protocol {

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
}

void encode_u16(std::uint8_t* out, std::uint16_t value) {
    out[0] = static_cast<std::uint8_t>(value);
    out[1] = static_cast<std::uint8_t>(value >> 8);
}

void encode_u32(std::uint8_t* out, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        out[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

void encode_u64(std::uint8_t* out, std::uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) {
        out[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

std::uint16_t decode_u16(const std::uint8_t* in) {
    return static_cast<std::uint16_t>(in[0]) |
           (static_cast<std::uint16_t>(in[1]) << 8);
}

std::uint32_t decode_u32(const std::uint8_t* in) {
    std::uint32_t value = 0;

    for (unsigned i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(in[i]) << (8 * i);
    }

    return value;
}

std::uint64_t decode_u64(const std::uint8_t* in) {
    std::uint64_t value = 0;

    for (unsigned i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(in[i]) << (8 * i);
    }

    return value;
}

// Handles partial read, EINTR and EOF.
enum class ReadResult {
    OK,
    EOF_REACHED,
    ERROR
};

ReadResult read_exact(
    int fd,
    void* buffer,
    std::size_t size,
    bool allow_clean_eof
) {
    auto* bytes = static_cast<std::uint8_t*>(buffer);
    std::size_t total = 0;

    while (total < size) {
        ssize_t result = ::read(fd, bytes + total, size - total);

        if (result > 0) {
            total += static_cast<std::size_t>(result);
            continue;
        }

        if (result == 0) {
            if (total == 0 && allow_clean_eof) {
                return ReadResult::EOF_REACHED;
            }

            return ReadResult::ERROR;
        }

        if (errno == EINTR) {
            continue;
        }

        return ReadResult::ERROR;
    }

    return ReadResult::OK;
}

// Handles partial write and EINTR.
bool write_exact(int fd, const void* buffer, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(buffer);
    std::size_t total = 0;

    while (total < size) {
        ssize_t result = ::write(fd, bytes + total, size - total);

        if (result > 0) {
            total += static_cast<std::size_t>(result);
            continue;
        }

        if (result < 0 && errno == EINTR) {
            continue;
        }

        return false;
    }

    return true;
}

} // namespace

bool send_message(
    int fd,
    MessageType type,
    const std::vector<std::uint8_t>& payload,
    std::string* error
) {
    if (payload.size() > MAX_PAYLOAD_SIZE) {
        set_error(error, "Payload exceeds maximum allowed size");
        return false;
    }

    const auto raw_type = static_cast<std::uint16_t>(type);

    if (raw_type < 1 || raw_type > 6) {
        set_error(error, "Invalid message type");
        return false;
    }

    std::uint8_t header[HEADER_SIZE]{};

    encode_u32(header, MAGIC);
    encode_u16(header + 4, VERSION);
    encode_u16(header + 6, raw_type);
    encode_u64(header + 8, static_cast<std::uint64_t>(payload.size()));

    if (!write_exact(fd, header, HEADER_SIZE)) {
        set_error(error, "Failed to write message header");
        return false;
    }

    if (!payload.empty() &&
        !write_exact(fd, payload.data(), payload.size())) {
        set_error(error, "Failed to write message payload");
        return false;
    }

    return true;
}

ReceiveStatus receive_message(
    int fd,
    Message& message,
    std::string* error
) {
    std::uint8_t header[HEADER_SIZE]{};

    ReadResult result = read_exact(
        fd, header, HEADER_SIZE, true
    );

    if (result == ReadResult::EOF_REACHED) {
        return ReceiveStatus::CLEAN_EOF;
    }

    if (result == ReadResult::ERROR) {
        set_error(error, "Incomplete or failed message header");
        return ReceiveStatus::ERROR;
    }

    const std::uint32_t magic = decode_u32(header);
    const std::uint16_t version = decode_u16(header + 4);
    const std::uint16_t raw_type = decode_u16(header + 6);
    const std::uint64_t payload_size = decode_u64(header + 8);

    if (magic != MAGIC) {
        set_error(error, "Invalid message magic number");
        return ReceiveStatus::ERROR;
    }

    if (version != VERSION) {
        set_error(error, "Unsupported protocol version");
        return ReceiveStatus::ERROR;
    }

    if (raw_type < 1 || raw_type > 6) {
        set_error(error, "Unknown message type");
        return ReceiveStatus::ERROR;
    }

    if (payload_size > MAX_PAYLOAD_SIZE ||
        payload_size > std::numeric_limits<std::size_t>::max()) {
        set_error(error, "Invalid payload size");
        return ReceiveStatus::ERROR;
    }

    message.type = static_cast<MessageType>(raw_type);
    message.payload.clear();

    try {
        message.payload.resize(static_cast<std::size_t>(payload_size));
    } catch (...) {
        set_error(error, "Unable to allocate message payload");
        return ReceiveStatus::ERROR;
    }

    if (!message.payload.empty()) {
        result = read_exact(
            fd,
            message.payload.data(),
            message.payload.size(),
            false
        );

        if (result != ReadResult::OK) {
            set_error(error, "Incomplete or failed message payload");
            return ReceiveStatus::ERROR;
        }
    }

    return ReceiveStatus::OK;
}

// ---------------- Payload serialization ----------------

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    std::uint8_t bytes[4];
    encode_u32(bytes, value);
    out.insert(out.end(), bytes, bytes + 4);
}

void append_u64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    std::uint8_t bytes[8];
    encode_u64(bytes, value);
    out.insert(out.end(), bytes, bytes + 8);
}

void append_double(std::vector<std::uint8_t>& out, double value) {
    static_assert(sizeof(double) == 8);
    static_assert(std::numeric_limits<double>::is_iec559);

    std::uint64_t bits;
    std::memcpy(&bits, &value, sizeof(bits));

    append_u64(out, bits);
}

void append_string(
    std::vector<std::uint8_t>& out,
    const std::string& value
) {
    append_u64(out, static_cast<std::uint64_t>(value.size()));

    out.insert(
        out.end(),
        value.begin(),
        value.end()
    );
}

// ---------------- Payload deserialization ----------------

bool read_u32(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    std::uint32_t& value
) {
    if (offset > data.size() || data.size() - offset < 4) {
        return false;
    }

    value = decode_u32(data.data() + offset);
    offset += 4;

    return true;
}

bool read_u64(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    std::uint64_t& value
) {
    if (offset > data.size() || data.size() - offset < 8) {
        return false;
    }

    value = decode_u64(data.data() + offset);
    offset += 8;

    return true;
}

bool read_double(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    double& value
) {
    std::uint64_t bits;

    if (!read_u64(data, offset, bits)) {
        return false;
    }

    std::memcpy(&value, &bits, sizeof(value));

    return std::isfinite(value);
}

bool read_string(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    std::string& value
) {
    std::uint64_t length;

    if (!read_u64(data, offset, length)) {
        return false;
    }

    if (length > data.size() - offset) {
        return false;
    }

    value.assign(
        reinterpret_cast<const char*>(data.data() + offset),
        static_cast<std::size_t>(length)
    );

    offset += static_cast<std::size_t>(length);

    return true;
}

} // namespace protocol
