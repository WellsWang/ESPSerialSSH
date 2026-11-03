#include "ring_buffer.h"

#include <assert.h>
#include <string.h>

void ring_buffer_init(ring_buffer_t *rb, uint8_t *storage, size_t size)
{
    assert(rb != NULL);
    assert(storage != NULL);
    assert(size >= 2);
    assert((size & (size - 1)) == 0);

    rb->storage = storage;
    rb->size = size;
    rb->mask = size - 1;
    rb->head = 0;
    rb->tail = 0;
}

void ring_buffer_reset(ring_buffer_t *rb)
{
    rb->head = 0;
    rb->tail = 0;
}

size_t ring_buffer_used(const ring_buffer_t *rb)
{
    return rb->head - rb->tail;
}

size_t ring_buffer_free(const ring_buffer_t *rb)
{
    return rb->size - ring_buffer_used(rb);
}

size_t ring_buffer_write(ring_buffer_t *rb, const uint8_t *data, size_t len)
{
    size_t free_bytes = ring_buffer_free(rb);
    size_t to_write = (len < free_bytes) ? len : free_bytes;
    size_t head = rb->head;

    for (size_t i = 0; i < to_write; i++) {
        rb->storage[(head + i) & rb->mask] = data[i];
    }

    __sync_synchronize();
    rb->head = head + to_write;
    return to_write;
}

size_t ring_buffer_read(ring_buffer_t *rb, uint8_t *data, size_t len)
{
    size_t used = ring_buffer_used(rb);
    size_t to_read = (len < used) ? len : used;
    size_t tail = rb->tail;

    for (size_t i = 0; i < to_read; i++) {
        data[i] = rb->storage[(tail + i) & rb->mask];
    }

    __sync_synchronize();
    rb->tail = tail + to_read;
    return to_read;
}
