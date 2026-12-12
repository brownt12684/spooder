#include "servo2040_protocol.h"

#include <string.h>

void servo2040_build_get_request(uint8_t start_index, uint8_t count, uint8_t request[3])
{
    request[0] = SERVO2040_GET_COMMAND;
    request[1] = start_index;
    request[2] = count;
}

bool servo2040_build_pulse_frame(
    const int pulses[SERVO2040_SERVO_COUNT],
    uint8_t frame[SERVO2040_PULSE_FRAME_SIZE]
)
{
    frame[0] = SERVO2040_SET_COMMAND;
    frame[1] = 0;
    frame[2] = SERVO2040_SERVO_COUNT;
    for (size_t index = 0; index < SERVO2040_SERVO_COUNT; index++) {
        int pulse = pulses[index];
        if (pulse < 500 || pulse > 2500) {
            return false;
        }
        size_t offset = SERVO2040_RESPONSE_HEADER_SIZE + index * SERVO2040_VALUE_SIZE;
        frame[offset] = (uint8_t)(pulse & 0x7F);
        frame[offset + 1] = (uint8_t)((pulse >> 7) & 0x7F);
    }
    return true;
}

void servo2040_build_digital_frame(
    uint8_t pin,
    bool enabled,
    uint8_t frame[SERVO2040_DIGITAL_FRAME_SIZE]
)
{
    uint16_t value = enabled ? 1 : 0;
    frame[0] = SERVO2040_SET_COMMAND;
    frame[1] = pin;
    frame[2] = 1;
    frame[3] = (uint8_t)(value & 0x7F);
    frame[4] = (uint8_t)((value >> 7) & 0x7F);
}

void servo2040_parser_reset(servo2040_response_parser_t *parser)
{
    memset(parser, 0, sizeof(*parser));
}

servo2040_parse_result_t servo2040_parser_push(
    servo2040_response_parser_t *parser,
    const uint8_t *data,
    size_t data_length
)
{
    for (size_t index = 0; index < data_length; index++) {
        uint8_t byte = data[index];

        if (parser->length == 0 && byte != SERVO2040_GET_COMMAND) {
            continue;
        }
        if (parser->length >= sizeof(parser->bytes)) {
            servo2040_parser_reset(parser);
            return SERVO2040_PARSE_INVALID;
        }

        parser->bytes[parser->length++] = byte;

        if (parser->length == SERVO2040_RESPONSE_HEADER_SIZE) {
            uint8_t count = parser->bytes[2];
            if (count == 0 || count > SERVO2040_READABLE_COUNT) {
                servo2040_parser_reset(parser);
                return SERVO2040_PARSE_INVALID;
            }
            parser->expected_length = SERVO2040_RESPONSE_HEADER_SIZE + count * SERVO2040_VALUE_SIZE;
        }

        if (parser->expected_length != 0 && parser->length == parser->expected_length) {
            return SERVO2040_PARSE_COMPLETE;
        }
    }

    return SERVO2040_PARSE_INCOMPLETE;
}

size_t servo2040_decode_values(
    const servo2040_response_parser_t *parser,
    uint16_t *values,
    size_t value_capacity
)
{
    if (parser->expected_length == 0 || parser->length != parser->expected_length) {
        return 0;
    }

    size_t value_count = parser->bytes[2];
    if (value_count > value_capacity) {
        value_count = value_capacity;
    }

    for (size_t index = 0; index < value_count; index++) {
        size_t offset = SERVO2040_RESPONSE_HEADER_SIZE + index * SERVO2040_VALUE_SIZE;
        values[index] = (uint16_t)(parser->bytes[offset] & 0x7F) |
                        (uint16_t)((parser->bytes[offset + 1] & 0x7F) << 7);
    }

    return value_count;
}
