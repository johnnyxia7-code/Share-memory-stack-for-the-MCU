/**
 * @file    tc3xx_mpu_model.c
 * @brief   TEST HELPER, see tc3xx_mpu_model.h. The expected rights are derived
 *          here independently of the port under test.
 */
#include <stdio.h>
#include <stdlib.h>
#include "tc3xx_mpu_model.h"
#include "ShM_CfgTypes.h"
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_Hw.h"
#include "Stubs.h"

#define MODEL_MAX_OBJECTS   (64U)
#define MODEL_BASE          (0x70010000U)   /* inside the data RAM of CPU0 */
#define MODEL_SECTION_STEP  (0x00010000U)
#define MODEL_READ(p)       (1U << (2U * (uint32_t)(p)))
#define MODEL_WRITE(p)      (2U << (2U * (uint32_t)(p)))

typedef struct
{
    const volatile void *object;
    uint32_t             size;
    uint32_t             rights;    /* two bits per partition */
    uint32_t             range;
} Model_ObjectType;

static Model_ObjectType Model_Objects[MODEL_MAX_OBJECTS];
static uint32_t Model_NumObjects;
static uint32_t Model_Rights[SHM_TC3XX_DPR_COUNT];
static uint32_t Model_Used[SHM_TC3XX_DPR_COUNT];
static uint32_t Model_Ranges;

static void model_fail(const char *text)
{
    (void)fprintf(stderr, "tc3xx_mpu_model: %s\n", text);
    exit(2);
}

static void model_add(const volatile void *object, uint32_t size, uint32_t rights)
{
    uint32_t i;

    for (i = 0U; i < Model_NumObjects; i++)
    {
        if (Model_Objects[i].object == object)
        {
            /* the area of a channel with several readers */
            Model_Objects[i].rights |= rights;
            return;
        }
    }

    if (Model_NumObjects >= MODEL_MAX_OBJECTS)
    {
        model_fail("too many objects");
    }

    Model_Objects[Model_NumObjects].object = object;
    Model_Objects[Model_NumObjects].size = size;
    Model_Objects[Model_NumObjects].rights = rights;
    Model_NumObjects++;
}

static void model_collect(void)
{
    uint32_t i;
    uint32_t r;

    Model_NumObjects = 0U;

    for (i = 0U; i < ShM_Config.numPartitions; i++)
    {
        model_add(ShM_Config.partitions[i].state, (uint32_t)sizeof(ShM_PartitionStateType),
                  MODEL_READ(i) | MODEL_WRITE(i));
    }

    for (i = 0U; i < ShM_Config.numChannels; i++)
    {
        const ShM_ChannelCfgType *ch = &ShM_Config.channels[i];

        model_add(ch->writerArea.base, ch->writerArea.words * 4U,
                  MODEL_READ(ch->writer) | MODEL_WRITE(ch->writer));
        model_add(ch->writerCtx, (uint32_t)sizeof(ShM_WriterCtxType),
                  MODEL_READ(ch->writer) | MODEL_WRITE(ch->writer));

        for (r = 0U; r < ch->numReaders; r++)
        {
            const ShM_PartitionIdType reader = ch->readers[r].partition;

            model_add(ch->writerArea.base, ch->writerArea.words * 4U, MODEL_READ(reader));
            model_add(ch->readers[r].ctx, (uint32_t)sizeof(ShM_ReaderCtxType),
                      MODEL_READ(reader) | MODEL_WRITE(reader));

            if (ch->kind == SHM_KIND_QUEUE)
            {
                model_add(ch->readerArea.base, ch->readerArea.words * 4U,
                          MODEL_READ(reader) | MODEL_WRITE(reader) | MODEL_READ(ch->writer));
            }
        }
    }

    /* private data of the port; the target of the trap test is in a section
     * no partition can access */
    for (i = 0U; i < ShM_Tc3xx_Config.numPartitions; i++)
    {
        const ShM_Tc3xx_PartitionCfgType *pc = &ShM_Tc3xx_Config.partitions[i];

        if (pc->trapTest != NULL)
        {
            model_add(pc->trapTest, (uint32_t)sizeof(ShM_Tc3xx_TrapTestType),
                      MODEL_READ(i) | MODEL_WRITE(i));
        }

        if (pc->probeTarget != NULL)
        {
            model_add(pc->probeTarget, 4U, 0U);
        }
    }
}

void MpuModel_Program(void)
{
    uint32_t i;
    uint32_t g;
    uint32_t p;

    model_collect();
    Model_Ranges = 0U;
    Stub_Hw_ClearObjects();

    /* one section, and with it one range, per combination of rights */
    for (i = 0U; i < Model_NumObjects; i++)
    {
        for (g = 0U; (g < Model_Ranges) && (Model_Rights[g] != Model_Objects[i].rights); g++)
        {
        }

        if (g == Model_Ranges)
        {
            if (Model_Ranges >= SHM_TC3XX_DPR_COUNT)
            {
                model_fail("more sections than data protection ranges");
            }

            Model_Rights[g] = Model_Objects[i].rights;
            Model_Used[g] = 0U;
            Model_Ranges++;
        }

        Model_Objects[i].range = g;
        Stub_Hw_MapObject(Model_Objects[i].object, Model_Objects[i].size,
                          MODEL_BASE + (g * MODEL_SECTION_STEP) + Model_Used[g]);
        Model_Used[g] += (Model_Objects[i].size + 7U) & ~7U;
    }

    for (g = 0U; g < Model_Ranges; g++)
    {
        const uint32_t base = MODEL_BASE + (g * MODEL_SECTION_STEP);

        Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_L(g), base);
        Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_U(g), base + Model_Used[g]);
    }

    for (p = 0U; p < ShM_Config.numPartitions; p++)
    {
        uint32_t readEnable = 0U;
        uint32_t writeEnable = 0U;

        for (g = 0U; g < Model_Ranges; g++)
        {
            if ((Model_Rights[g] & MODEL_READ(p)) != 0U)
            {
                readEnable |= 1U << g;
            }

            if ((Model_Rights[g] & MODEL_WRITE(p)) != 0U)
            {
                writeEnable |= 1U << g;
            }
        }

        Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPRE(MpuModel_SetOf((ShM_PartitionIdType)p)), readEnable);
        Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPWE(MpuModel_SetOf((ShM_PartitionIdType)p)), writeEnable);
    }

    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_SYSCON, SHM_TC3XX_SYSCON_PROTEN);
}

void MpuModel_Enter(ShM_PartitionIdType partition)
{
    Stub_Hw_SetProtectionSet(MpuModel_SetOf(partition));
}

uint32_t MpuModel_SetOf(ShM_PartitionIdType partition)
{
    return (uint32_t)partition + 1U;
}

uint32_t MpuModel_RangeOf(const volatile void *object)
{
    uint32_t range = SHM_TC3XX_DPR_COUNT;
    uint32_t i;

    for (i = 0U; i < Model_NumObjects; i++)
    {
        if (Model_Objects[i].object == object)
        {
            range = Model_Objects[i].range;
        }
    }

    if (range == SHM_TC3XX_DPR_COUNT)
    {
        model_fail("object is not part of the configuration");
    }

    return range;
}

uint32_t MpuModel_NumRanges(void)
{
    return Model_Ranges;
}
