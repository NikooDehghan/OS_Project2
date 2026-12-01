
#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <cstddef>

namespace protocol {

constexpr std::uint32_t MAGIC = 0x4F535032;
constexpr std::uint16_t VERSION = 1;
constexpr std::size_t HEADER_SIZE = 16;
constexpr std::uint64_t MAX_PAYLOAD_SIZE = 2ULL * 1024 * 1024;

enum class MessageType : std::uint16_t {
    PATH          = 1,
    ROW           = 2,
    WORKER_RESULT = 3,
    ROW_RESULT    = 4,
    END           = 5,
    ERROR         = 6
};

struct Message {
    MessageType type;
    std::vector<std::uint8_t> payload;
};

enum class ReceiveStatus {
    OK,
    CLEAN_EOF,
    ERROR
};

// Complete message transmission
bool send_message(
    int fd,
    MessageType type,
    const std::vector<std::uint8_t>& payload,
    std::string* error = nullptr
);

ReceiveStatus receive_message(
    int fd,
    Message& message,
    std::string* error = nullptr
);

// Payload serialization
void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value);
void append_u64(std::vector<std::uint8_t>& out, std::uint64_t value);
void append_double(std::vector<std::uint8_t>& out, double value);
void append_string(std::vector<std::uint8_t>& out, const std::string& value);

// Payload deserialization
bool read_u32(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    std::uint32_t& value
);

bool read_u64(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    std::uint64_t& value
);

bool read_double(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    double& value
);

bool read_string(
    const std::vector<std::uint8_t>& data,
    std::size_t& offset,
    std::string& value
);

} // namespace protocol
