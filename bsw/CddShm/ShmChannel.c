/**
 * @file    ShmChannel.c
 * @brief   Lock-free single-producer/single-consumer rings in shared memory.
 *
 * Index hand-over between the two sides uses acquire/release ordering: the
 * producer publishes `head` only after the frame bytes are written, the
 * consumer publishes `tail` only after it copied the frame out.
 */
#include <string.h>

#include "ShmChannel.h"

#if defined(__GNUC__) || defined(__clang__)
#define SHM_LOAD(ptr)           __atomic_load_n((ptr), __ATOMIC_ACQUIRE)
#define SHM_STORE(ptr, value)   __atomic_store_n((ptr), (value), __ATOMIC_RELEASE)
#else
/* Other compilers: map these two macros to the atomic or barrier primitives of
 * the platform.  The volatile access below is only sufficient on a single core. */
#define SHM_LOAD(ptr)           (*(volatile uint32*)(ptr))
#define SHM_STORE(ptr, value)   (*(volatile uint32*)(ptr) = (value))
#endif

#define SHM_ALIGN4(n)           (((n) + 3u) & ~(uint32)3u)

static uint32 ShmChannel_RingSize(uint32 regionSize)
{
    /* Two equal rings, each header + data, data size a multiple of 4. */
    uint32 half = (regionSize / 2u) & ~(uint32)7u;

    return half;
}

static boolean ShmChannel_HeaderValid(const ShmChannel_RingHeaderType* ring, uint32 capacity)
{
    return (boolean)((ring->magic == SHMCHANNEL_MAGIC) && (ring->version == SHMCHANNEL_LAYOUT_VERSION) &&
                     (ring->capacity == capacity));
}

/* Copies into the ring with wrap-around. */
static void ShmChannel_Put(uint8* ringData, uint32 capacity, uint32 offset, const uint8* src, uint32 length)
{
    uint32 first = capacity - offset;

    if (length <= first) {
        (void)memcpy(&ringData[offset], src, (size_t)length);
    } else {
        (void)memcpy(&ringData[offset], src, (size_t)first);
        (void)memcpy(ringData, &src[first], (size_t)(length - first));
    }
}

static void ShmChannel_Get(const uint8* ringData, uint32 capacity, uint32 offset, uint8* dst, uint32 length)
{
    uint32 first = capacity - offset;

    if (length <= first) {
        (void)memcpy(dst, &ringData[offset], (size_t)length);
    } else {
        (void)memcpy(dst, &ringData[offset], (size_t)first);
        (void)memcpy(&dst[first], ringData, (size_t)(length - first));
    }
}

static void ShmChannel_EncodeHeader(uint8* header, uint16 id, uint16 length)
{
#if defined(SHMCHANNEL_FRAME_BIG_ENDIAN)
    header[0] = (uint8)(id >> 8);
    header[1] = (uint8)id;
    header[2] = (uint8)(length >> 8);
    header[3] = (uint8)length;
#else
    (void)memcpy(&header[0], (const uint8*)&id, sizeof(id));
    (void)memcpy(&header[2], (const uint8*)&length, sizeof(length));
#endif
}

static void ShmChannel_DecodeHeader(const uint8* header, uint16* id, uint16* length)
{
#if defined(SHMCHANNEL_FRAME_BIG_ENDIAN)
    *id     = (uint16)(((uint16)header[0] << 8) | header[1]);
    *length = (uint16)(((uint16)header[2] << 8) | header[3]);
#else
    (void)memcpy((uint8*)id, &header[0], sizeof(*id));
    (void)memcpy((uint8*)length, &header[2], sizeof(*length));
#endif
}

ShmChannel_ResultType ShmChannel_Format(void* region, uint32 regionSize)
{
    ShmChannel_ResultType retVal;
    uint32 ringSize = ShmChannel_RingSize(regionSize);

    if ((region == NULL_PTR) || (regionSize < SHMCHANNEL_MIN_REGION_SIZE)) {
        retVal = SHMCHANNEL_E_PARAM;
    } else {
        uint8 i;

        for (i = 0u; i < 2u; i++) {
            ShmChannel_RingHeaderType* ring = (ShmChannel_RingHeaderType*)(void*)&((uint8*)region)[i * ringSize];

            (void)memset(ring, 0, sizeof(*ring));
            ring->capacity = ringSize - (uint32)sizeof(ShmChannel_RingHeaderType);
            ring->version  = SHMCHANNEL_LAYOUT_VERSION;
            SHM_STORE(&ring->head, 0u);
            SHM_STORE(&ring->tail, 0u);
            ring->magic = SHMCHANNEL_MAGIC;             /* written last: marks the ring as usable */
        }
        retVal = SHMCHANNEL_OK;
    }

    return retVal;
}

ShmChannel_ResultType ShmChannel_Attach(ShmChannel_Type* channel, void* region, uint32 regionSize, uint8 side)
{
    ShmChannel_ResultType retVal;
    uint32                     ringSize = ShmChannel_RingSize(regionSize);
    uint32                     capacity = ringSize - (uint32)sizeof(ShmChannel_RingHeaderType);

    if ((channel == NULL_PTR) || (region == NULL_PTR) || (regionSize < SHMCHANNEL_MIN_REGION_SIZE) || (side > 1u)) {
        retVal = SHMCHANNEL_E_PARAM;
    } else {
        ShmChannel_RingHeaderType* ring0;
        ShmChannel_RingHeaderType* ring1;

        ring0 = (ShmChannel_RingHeaderType*)region;
        ring1 = (ShmChannel_RingHeaderType*)(void*)&((uint8*)region)[ringSize];
        if ((ShmChannel_HeaderValid(ring0, capacity) == FALSE) || (ShmChannel_HeaderValid(ring1, capacity) == FALSE)) {
            retVal = SHMCHANNEL_E_LAYOUT;
        } else {
            channel->tx     = (side == 0u) ? ring0 : ring1;
            channel->rx     = (side == 0u) ? ring1 : ring0;
            channel->txData = &((uint8*)channel->tx)[sizeof(ShmChannel_RingHeaderType)];
            channel->rxData = &((uint8*)channel->rx)[sizeof(ShmChannel_RingHeaderType)];
            /* Kept in private memory: the copy in the ring header can be overwritten by the peer. */
            channel->capacity = capacity;
            retVal = SHMCHANNEL_OK;
        }
    }

    return retVal;
}

/* Free bytes of a ring; one slot of 4 bytes stays unused to tell full from empty. */
static uint32 ShmChannel_Free(uint32 capacity, uint32 head, uint32 tail)
{
    uint32 used = (head >= tail) ? (head - tail) : (capacity - tail + head);

    return capacity - used - 4u;
}

uint32 ShmChannel_TxFree(const ShmChannel_Type* channel)
{
    uint32 retVal;

    if ((channel == NULL_PTR) || (channel->tx == NULL_PTR)) {
        retVal = 0u;
    } else {
        uint32 capacity;
        uint32 head;
        uint32 tail;

        capacity = channel->capacity;
        head     = channel->tx->head;                       /* own index */
        tail     = SHM_LOAD(&channel->tx->tail);
        if ((head >= capacity) || (tail >= capacity) || ((head & 3u) != 0u) || ((tail & 3u) != 0u)) {
            retVal = 0u;                                      /* peer wrote nonsense: refuse to send */
        } else {
            uint32 space;

            space = ShmChannel_Free(capacity, head, tail);
            retVal = (space > SHMCHANNEL_FRAME_HEADER_SIZE) ? (space - SHMCHANNEL_FRAME_HEADER_SIZE) : 0u;
        }
    }

    return retVal;
}

ShmChannel_ResultType ShmChannel_Send(ShmChannel_Type* channel, uint16 id, const uint8* data, uint16 length)
{
    ShmChannel_ResultType retVal;
    uint32 frameSize = SHM_ALIGN4(SHMCHANNEL_FRAME_HEADER_SIZE + (uint32)length);

    if ((channel == NULL_PTR) || (channel->tx == NULL_PTR) || ((data == NULL_PTR) && (length > 0u))) {
        retVal = SHMCHANNEL_E_PARAM;
    } else {
        uint32 capacity;

        capacity = channel->capacity;
        if (frameSize > (capacity - 4u)) {
            retVal = SHMCHANNEL_E_TOO_LONG;
        } else {
            uint8 header[SHMCHANNEL_FRAME_HEADER_SIZE];
            uint32 head;
            uint32 tail;

            head = channel->tx->head;                           /* only this side writes it */
            tail = SHM_LOAD(&channel->tx->tail);
            if ((head >= capacity) || (tail >= capacity) || ((head & 3u) != 0u) || ((tail & 3u) != 0u)) {
                retVal = SHMCHANNEL_E_CORRUPT;
            } else if (ShmChannel_Free(capacity, head, tail) < frameSize) {
                retVal = SHMCHANNEL_E_FULL;
            } else {
                ShmChannel_EncodeHeader(header, id, length);
                ShmChannel_Put(channel->txData, capacity, head, header, SHMCHANNEL_FRAME_HEADER_SIZE);
                if (length > 0u) {
                    ShmChannel_Put(channel->txData, capacity, (head + SHMCHANNEL_FRAME_HEADER_SIZE) % capacity, data, length);
                }
                SHM_STORE(&channel->tx->head, (head + frameSize) % capacity);       /* publish the frame */
                retVal = SHMCHANNEL_OK;
            }
        }
    }

    return retVal;
}

boolean ShmChannel_RxAvailable(const ShmChannel_Type* channel)
{
    boolean retVal;

    if ((channel == NULL_PTR) || (channel->rx == NULL_PTR)) {
        retVal = FALSE;
    } else {
        retVal = (boolean)(SHM_LOAD(&channel->rx->head) != channel->rx->tail);
    }

    return retVal;
}

ShmChannel_ResultType ShmChannel_Receive(ShmChannel_Type* channel, uint16* id, uint8* buffer, uint16 bufferSize,
                                         uint16* length)
{
    ShmChannel_ResultType retVal;
    uint16 frameId = 0u;
    uint16 frameLength = 0u;

    if ((channel == NULL_PTR) || (channel->rx == NULL_PTR) || (id == NULL_PTR) || (length == NULL_PTR) ||
        ((buffer == NULL_PTR) && (bufferSize > 0u))) {
        retVal = SHMCHANNEL_E_PARAM;
    } else {
        uint8 header[SHMCHANNEL_FRAME_HEADER_SIZE];
        uint32 capacity;
        uint32 head;
        uint32 tail;
        uint32 used;
        uint32 frameSize;

        capacity = channel->capacity;
        tail     = channel->rx->tail;                       /* only this side writes it */
        head     = SHM_LOAD(&channel->rx->head);
        if (head == tail) {
            retVal = SHMCHANNEL_E_EMPTY;
        } else {
            /* Everything read from the region is validated before it is used. */
            if ((head >= capacity) || (tail >= capacity) || ((head & 3u) != 0u) || ((tail & 3u) != 0u)) {
                SHM_STORE(&channel->rx->tail, (head < capacity) ? (head & ~(uint32)3u) : 0u);
                retVal = SHMCHANNEL_E_CORRUPT;
            } else {
                used = (head >= tail) ? (head - tail) : (capacity - tail + head);
                ShmChannel_Get(channel->rxData, capacity, tail, header, SHMCHANNEL_FRAME_HEADER_SIZE);
                ShmChannel_DecodeHeader(header, &frameId, &frameLength);
                frameSize = SHM_ALIGN4(SHMCHANNEL_FRAME_HEADER_SIZE + (uint32)frameLength);
                if (frameSize > used) {
                    SHM_STORE(&channel->rx->tail, head);            /* resynchronise: drop everything pending */
                    retVal = SHMCHANNEL_E_CORRUPT;
                } else if (frameLength > bufferSize) {
                    SHM_STORE(&channel->rx->tail, (tail + frameSize) % capacity);
                    *id     = frameId;
                    *length = frameLength;
                    retVal = SHMCHANNEL_E_TOO_LONG;
                } else {
                    if (frameLength > 0u) {
                        ShmChannel_Get(channel->rxData, capacity, (tail + SHMCHANNEL_FRAME_HEADER_SIZE) % capacity, buffer,
                                       frameLength);
                    }
                    *id     = frameId;
                    *length = frameLength;
                    SHM_STORE(&channel->rx->tail, (tail + frameSize) % capacity);       /* release the space */
                    retVal = SHMCHANNEL_OK;
                }
            }
        }
    }

    return retVal;
}
