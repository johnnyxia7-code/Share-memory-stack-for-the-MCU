/**
 * @file    ShM_FvM.c
 * @brief   Freshness value manager: trip counter in data flash (Fee).
 */
#include "ShM_FvM.h"
#include "ShM_FvM_Prv.h"
#include "ShM_Crc.h"
#include "Fee.h"

#define SHM_FVM_NUM_BLOCKS      (2U)

/* Linked into RAM that only privileged code can write (see ShM_MemMap.h). */
#define SHM_FVM_START_SEC_VAR_INIT_32
#include "ShM_MemMap.h"
ShM_FvM_StateType ShM_FvM_State =
{
    { 0U, 0xFFFFFFFFU },
    { (uint32_t)SHM_FVM_UNINIT, ~(uint32_t)SHM_FVM_UNINIT }
};
#define SHM_FVM_STOP_SEC_VAR_INIT_32
#include "ShM_MemMap.h"

static const uint16 ShM_FvM_BlockNumber[SHM_FVM_NUM_BLOCKS] =
{
    SHM_FVM_FEE_BLOCK_A,
    SHM_FVM_FEE_BLOCK_B
};

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */

static void ShM_FvM_Set(ShM_Red32Type *var, uint32_t value)
{
    var->v = value;
    var->n = ~value;
}

static void ShM_FvM_PutU32(uint8 *buffer, uint32_t offset, uint32_t value)
{
    buffer[offset] = (uint8)(value & 0xFFU);
    buffer[offset + 1U] = (uint8)((value >> 8U) & 0xFFU);
    buffer[offset + 2U] = (uint8)((value >> 16U) & 0xFFU);
    buffer[offset + 3U] = (uint8)((value >> 24U) & 0xFFU);
}

static uint32_t ShM_FvM_GetU32(const uint8 *buffer, uint32_t offset)
{
    return ((uint32_t)buffer[offset]) |
           ((uint32_t)buffer[offset + 1U] << 8U) |
           ((uint32_t)buffer[offset + 2U] << 16U) |
           ((uint32_t)buffer[offset + 3U] << 24U);
}

static uint32_t ShM_FvM_RecordCrc(const uint8 *record)
{
    return ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), record, SHM_FVM_OFS_CRC));
}

static void ShM_FvM_Encode(uint8 *record, uint32_t trip)
{
    ShM_FvM_PutU32(record, SHM_FVM_OFS_MAGIC, SHM_FVM_MAGIC);
    ShM_FvM_PutU32(record, SHM_FVM_OFS_TRIP, trip);
    ShM_FvM_PutU32(record, SHM_FVM_OFS_TRIP_INV, ~trip);
    ShM_FvM_PutU32(record, SHM_FVM_OFS_CRC, ShM_FvM_RecordCrc(record));
}

/* true and *trip set if the record is authentic in the sense of the format. */
static boolean ShM_FvM_Decode(const uint8 *record, uint32_t *trip)
{
    const uint32_t value = ShM_FvM_GetU32(record, SHM_FVM_OFS_TRIP);
    boolean valid = FALSE;

    if ((ShM_FvM_GetU32(record, SHM_FVM_OFS_MAGIC) == SHM_FVM_MAGIC) &&
        (ShM_FvM_GetU32(record, SHM_FVM_OFS_TRIP_INV) == (uint32_t)(~value)) &&
        (ShM_FvM_GetU32(record, SHM_FVM_OFS_CRC) == ShM_FvM_RecordCrc(record)) &&
        (value <= SHM_FVM_TRIP_MAX))
    {
        *trip = value;
        valid = TRUE;
    }

    return valid;
}

/* Status, SHM_FVM_UNINIT if the redundant copy does not match. */
static ShM_FvM_StatusType ShM_FvM_Status(void)
{
    const ShM_FvM_StateType *state = &ShM_FvM_State;
    ShM_FvM_StatusType status = SHM_FVM_UNINIT;

    if (state->status.n == (uint32_t)(~state->status.v))
    {
        status = (ShM_FvM_StatusType)state->status.v;
    }

    return status;
}

/* Stored trip counter, 0 if the redundant copy does not match or the value is
 * out of range. */
static uint32_t ShM_FvM_Trip(void)
{
    const ShM_FvM_StateType *state = &ShM_FvM_State;
    uint32_t trip = 0U;

    if ((state->trip.n == (uint32_t)(~state->trip.v)) && (state->trip.v <= SHM_FVM_TRIP_MAX))
    {
        trip = state->trip.v;
    }

    return trip;
}

/* Runs the memory stack until the accepted job has finished. Bounded. */
static MemIf_JobResultType ShM_FvM_WaitJob(void)
{
    MemIf_JobResultType result = Fee_GetJobResult();
    uint32_t cycles = 0U;

    while ((result == MEMIF_JOB_PENDING) && (cycles < SHM_FVM_MAX_POLL_CYCLES))
    {
        SHM_FVM_MEMSTACK_MAINFUNCTION();
        result = Fee_GetJobResult();
        cycles++;
    }

    if (result == MEMIF_JOB_PENDING)
    {
        Fee_Cancel();
        result = MEMIF_JOB_FAILED;
    }

    return result;
}

typedef uint8 ShM_FvM_ReadType;
#define SHM_FVM_READ_VALID      ((ShM_FvM_ReadType)0x11U)  /**< record decoded          */
#define SHM_FVM_READ_EMPTY      ((ShM_FvM_ReadType)0x22U)  /**< no usable record        */
#define SHM_FVM_READ_ERROR      ((ShM_FvM_ReadType)0x44U)  /**< Fee failed              */

static ShM_FvM_ReadType ShM_FvM_ReadBlock(uint32_t block, uint32_t *trip)
{
    uint8 record[SHM_FVM_RECORD_LEN] = { 0 };
    ShM_FvM_ReadType ret = SHM_FVM_READ_ERROR;

    if (Fee_Read(ShM_FvM_BlockNumber[block], 0U, record, (uint16)SHM_FVM_RECORD_LEN) == E_OK)
    {
        const MemIf_JobResultType result = ShM_FvM_WaitJob();

        if (result == MEMIF_JOB_OK)
        {
            ret = (ShM_FvM_Decode(record, trip) == TRUE) ? SHM_FVM_READ_VALID
                                                         : SHM_FVM_READ_EMPTY;
        }
        else if ((result == MEMIF_BLOCK_INVALID) || (result == MEMIF_BLOCK_INCONSISTENT))
        {
            ret = SHM_FVM_READ_EMPTY;
        }
        else
        {
            /* MEMIF_JOB_FAILED / MEMIF_JOB_CANCELED */
        }
    }

    return ret;
}

/* Writes @p trip into @p block and confirms it by reading the block back. */
static boolean ShM_FvM_WriteBlock(uint32_t block, uint32_t trip)
{
    uint8 record[SHM_FVM_RECORD_LEN];
    uint32_t readBack = 0U;
    boolean ok = FALSE;

    ShM_FvM_Encode(record, trip);

    if ((Fee_Write(ShM_FvM_BlockNumber[block], record) == E_OK) &&
        (ShM_FvM_WaitJob() == MEMIF_JOB_OK) &&
        (ShM_FvM_ReadBlock(block, &readBack) == SHM_FVM_READ_VALID) &&
        (readBack == trip))
    {
        ok = TRUE;
    }

    return ok;
}

/* Reads both blocks.
 * numValid: number of valid records, numError: number of failed reads,
 * latest: highest valid trip counter, target: block to overwrite next. */
static void ShM_FvM_Scan(uint32_t *numValid, uint32_t *numError, uint32_t *latest,
                         uint32_t *target)
{
    uint32_t block;

    *numValid = 0U;
    *numError = 0U;
    *latest = 0U;
    *target = 0U;

    for (block = 0U; block < SHM_FVM_NUM_BLOCKS; block++)
    {
        uint32_t trip = 0U;
        const ShM_FvM_ReadType read = ShM_FvM_ReadBlock(block, &trip);

        if (read == SHM_FVM_READ_VALID)
        {
            if ((*numValid == 0U) || (trip > *latest))
            {
                /* this block is the newest so far: the other one is the target */
                *latest = trip;
                *target = (SHM_FVM_NUM_BLOCKS - 1U) - block;
            }

            (*numValid)++;
        }
        else if (read == SHM_FVM_READ_ERROR)
        {
            (*numError)++;
        }
        else
        {
            /* empty block: stays the target unless the other one is older */
            if (*numValid == 0U)
            {
                *target = block;
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* API                                                                       */
/* ------------------------------------------------------------------------- */

Std_ReturnType ShM_FvM_Init(void)
{
    ShM_FvM_StatusType status;
    uint32_t numValid;
    uint32_t numError;
    uint32_t latest;
    uint32_t target;

    ShM_FvM_Set(&ShM_FvM_State.trip, 0U);
    ShM_FvM_Set(&ShM_FvM_State.status, (uint32_t)SHM_FVM_UNINIT);

    ShM_FvM_Scan(&numValid, &numError, &latest, &target);

    if (numValid == 0U)
    {
        status = (numError == 0U) ? SHM_FVM_NOT_PROVISIONED : SHM_FVM_MEM_ERROR;
    }
    else
    {
        /* With one usable record only, the lost one may have held the higher
         * value, i.e. the trip counter of the previous start: skip it, so
         * that no trip counter is ever used twice. */
        uint32_t step = 1U;

        if (numValid < SHM_FVM_NUM_BLOCKS)
        {
            step = 2U;
        }

        if ((SHM_FVM_TRIP_MAX - latest) < step)
        {
            status = SHM_FVM_EXHAUSTED;
        }
        else if (ShM_FvM_WriteBlock(target, latest + step) == TRUE)
        {
            ShM_FvM_Set(&ShM_FvM_State.trip, latest + step);
            status = SHM_FVM_READY;
        }
        else
        {
            status = SHM_FVM_MEM_ERROR;
        }
    }

    ShM_FvM_Set(&ShM_FvM_State.status, (uint32_t)status);

    return (status == SHM_FVM_READY) ? E_OK : E_NOT_OK;
}

Std_ReturnType ShM_FvM_Provision(void)
{
    Std_ReturnType ret = E_NOT_OK;
    uint32_t numValid;
    uint32_t numError;
    uint32_t latest;
    uint32_t target;

    ShM_FvM_Scan(&numValid, &numError, &latest, &target);

    /* never lowers an existing counter */
    if ((numValid == 0U) && (numError == 0U) &&
        (ShM_FvM_WriteBlock(0U, 0U) == TRUE) && (ShM_FvM_WriteBlock(1U, 0U) == TRUE))
    {
        ret = E_OK;
    }

    return ret;
}

Std_ReturnType ShM_FvM_GetTripCounter(uint32 *tripCounter)
{
    Std_ReturnType ret = E_NOT_OK;

    if (tripCounter != NULL_PTR)
    {
        const ShM_FvM_StatusType status = ShM_FvM_Status();
        const uint32_t trip = ShM_FvM_Trip();

        *tripCounter = 0U;

        if (((status == SHM_FVM_READY) || (status == SHM_FVM_USED)) && (trip != 0U))
        {
            *tripCounter = (uint32)trip;
            ret = E_OK;
        }
    }

    return ret;
}

Std_ReturnType ShM_FvM_TakeTripCounter(uint32 *tripCounter)
{
    Std_ReturnType ret = E_NOT_OK;

    if (tripCounter != NULL_PTR)
    {
        const uint32_t trip = ShM_FvM_Trip();

        *tripCounter = 0U;

        if ((ShM_FvM_Status() == SHM_FVM_READY) && (trip != 0U))
        {
            /* handed out once: a second initialisation gets no epoch */
            ShM_FvM_Set(&ShM_FvM_State.status, (uint32_t)SHM_FVM_USED);
            *tripCounter = (uint32)trip;
            ret = E_OK;
        }
    }

    return ret;
}

ShM_FvM_StatusType ShM_FvM_GetStatus(void)
{
    return ShM_FvM_Status();
}
