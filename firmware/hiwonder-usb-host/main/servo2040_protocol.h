#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SERVO2040_SERVO_COUNT 18
#define SERVO2040_READABLE_COUNT 26
#define SERVO2040_GET_COMMAND 0xC7
#define SERVO2040_SET_COMMAND 0xD3
#define SERVO2040_RESPONSE_HEADER_SIZE 3
#define SERVO2040_VALUE_SIZE 2
#define SERVO2040_PULSE_FRAME_SIZE 39
#define SERVO2040_DIGITAL_FRAME_SIZE 5
#define SERVO2040_MAX_PACKET_SIZE \
    (SERVO2040_RESPONSE_HEADER_SIZE + SERVO2040_READABLE_COUNT * SERVO2040_VALUE_SIZE)

typedef enum {
    SERVO2040_PARSE_INCOMPLETE = 0,
    SERVO2040_PARSE_COMPLETE,
    SERVO2040_PARSE_INVALID,
} servo2040_parse_result_t;

typedef struct {
    uint8_t bytes[SERVO2040_MAX_PACKET_SIZE];
    size_t length;
    size_t expected_length;
} servo2040_response_parser_t;

void servo2040_build_get_request(uint8_t start_index, uint8_t count, uint8_t request[3]);
bool servo2040_build_pulse_frame(
    const int pulses[SERVO2040_SERVO_COUNT],
    uint8_t frame[SERVO2040_PULSE_FRAME_SIZE]
);
void servo2040_build_digital_frame(
    uint8_t pin,
    bool enabled,
    uint8_t frame[SERVO2040_DIGITAL_FRAME_SIZE]
);
void servo2040_parser_reset(servo2040_response_parser_t *parser);
servo2040_parse_result_t servo2040_parser_push(
    servo2040_response_parser_t *parser,
    const uint8_t *data,
    size_t data_length
);
size_t servo2040_decode_values(
    const servo2040_response_parser_t *parser,
    uint16_t *values,
    size_t value_capacity
);

#ifdef __cplusplus
}
#endif
