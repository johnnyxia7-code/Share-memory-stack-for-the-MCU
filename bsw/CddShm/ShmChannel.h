/**
 * @file    ShmChannel.h
 * @brief   Bidirectional message channel in a shared memory region.
 *
 * The region holds two single-producer/single-consumer rings, one per
 * direction.  Each side writes only the head of its transmit ring and the tail
 * of its receive ring, so no lock is needed between two cores (or between an
 * MCU core and a processor running another OS).  This file has no AUTOSAR
 * dependencies beyond the platform types and can be compiled into the peer
 * as it is.
 *
 *   region:  [ ring 0 header | ring 0 data ][ ring 1 header | ring 1 data ]
 *   side 0 transmits on ring 0 and receives on ring 1, side 1 the opposite.
 *
 *   frame:   uint16 id | uint16 length | payload | padding to 4 bytes
 *            (id and length in the byte order of the CPUs; both sides of a
 *            shared memory region share one byte order in practice - define
 *            SHMCHANNEL_FRAME_BIG_ENDIAN on both sides for a fixed order)
 *
 * Neither side trusts what it finds in the shared region: the ring size is
 * taken from the region size at attach time and kept in private memory, and
 * inconsistent indices or lengths make a side drop the pending data and report
 * an error instead of accessing memory outside the region.
 */
#ifndef SHMCHANNEL_H
#define SHMCHANNEL_H

#include "Std_Types.h"

#define SHMCHANNEL_MAGIC              0x53484D43u     /* "SHMC" */
#define SHMCHANNEL_LAYOUT_VERSION     1u
#define SHMCHANNEL_FRAME_HEADER_SIZE  4u
#define SHMCHANNEL_MIN_REGION_SIZE    128u

typedef enum {
    SHMCHANNEL_OK = 0,
    SHMCHANNEL_E_PARAM,         /**< invalid argument                              */
    SHMCHANNEL_E_LAYOUT,        /**< region not formatted or formatted differently */
    SHMCHANNEL_E_FULL,          /**< transmit ring has not enough free space       */
    SHMCHANNEL_E_EMPTY,         /**< nothing to receive                            */
    SHMCHANNEL_E_TOO_LONG,      /**< frame does not fit (ring or receive buffer)   */
    SHMCHANNEL_E_CORRUPT        /**< inconsistent ring content, receive ring reset */
} ShmChannel_ResultType;

/** Ring header as it lies in the shared region. */
typedef struct {
    uint32 magic;
    uint32 version;
    uint32 capacity;            /**< bytes of the data area, multiple of 4          */
    uint32 head;                /**< next write offset, owned by the producer       */
    uint32 tail;                /**< next read offset, owned by the consumer        */
    uint32 reserved[3];         /**< keeps the data area 8-byte aligned             */
} ShmChannel_RingHeaderType;

/** Endpoint of one side (private memory of that side). */
typedef struct {
    ShmChannel_RingHeaderType* tx;
    ShmChannel_RingHeaderType* rx;
    uint8*                     txData;
    uint8*                     rxData;
    uint32                     capacity;    /**< data bytes per ring, fixed at attach time */
} ShmChannel_Type;

/** Formats the region: both rings empty.  Done once by the side that owns the memory. */
ShmChannel_ResultType ShmChannel_Format(void* region, uint32 regionSize);

/** Attaches side 0 or 1 to a formatted region. */
ShmChannel_ResultType ShmChannel_Attach(ShmChannel_Type* channel, void* region, uint32 regionSize, uint8 side);

/** Appends one frame to the transmit ring. */
ShmChannel_ResultType ShmChannel_Send(ShmChannel_Type* channel, uint16 id, const uint8* data, uint16 length);

/**
 * Removes the oldest frame from the receive ring.  A frame longer than
 * @p bufferSize is dropped and reported with SHMCHANNEL_E_TOO_LONG.
 */
ShmChannel_ResultType ShmChannel_Receive(ShmChannel_Type* channel, uint16* id, uint8* buffer, uint16 bufferSize,
                                         uint16* length);

/** Bytes of payload that the largest frame accepted right now may carry. */
uint32 ShmChannel_TxFree(const ShmChannel_Type* channel);

/** TRUE if at least one frame waits in the receive ring. */
boolean ShmChannel_RxAvailable(const ShmChannel_Type* channel);

#endif /* SHMCHANNEL_H */
