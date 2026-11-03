#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Single-producer / single-consumer byte ring buffer.
 *
 * The storage size must be a power of two. The producer only writes `head`,
 * the consumer only writes `tail`, so no lock is required as long as each
 * side is used from exactly one task.
 */
typedef struct {
    uint8_t *storage;
    size_t size;      /* power of two */
    size_t mask;      /* size - 1 */
    volatile size_t head;
    volatile size_t tail;
} ring_buffer_t;

void ring_buffer_init(ring_buffer_t *rb, uint8_t *storage, size_t size);
void ring_buffer_reset(ring_buffer_t *rb);
size_t ring_buffer_used(const ring_buffer_t *rb);
size_t ring_buffer_free(const ring_buffer_t *rb);
size_t ring_buffer_write(ring_buffer_t *rb, const uint8_t *data, size_t len);
size_t ring_buffer_read(ring_buffer_t *rb, uint8_t *data, size_t len);
