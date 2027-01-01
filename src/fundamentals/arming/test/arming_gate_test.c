/*
 * NodeFlight - platform for embedded control systems
 * Copyright (C) Max Sikström
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * Checks the modules of src/fundamentals/arming through configurations: the inputs are parameters written between the
 * runs of a schedule, the permits are read from the links. The tests run in a task of the RTOS, as the schedules run in
 * tasks.
 *
 * The model time stands still but for arming_gate_test_dropout(): with the time of the host, a permit expires while the
 * computer lets the test wait.
 *
 * @program-verifies nffwfun-arm-1@1
 * @program-verifies nffwfun-arm-2@1
 * @program-verifies nffwfun-arm-3@1
 * @program-verifies nffwfun-arm-4@1
 */

#include "core/link.h"
#include "core/log.h"
#include "core/model_time.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"
#include "lib/arming.h"
#include "lib/prng.h"
#include "fundamentals/arming/arming_gate.h"
#include "model_time_sim.h"

#include "greatest.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Longest wait for a run */
#define ARMING_GATE_TEST_WAIT_TICKS 1000

/* The states of the gate, as the plan names them */
typedef enum {
    BLOCKED,
    READY,
    PRE_ARMED,
    ARMED,
    STATE_COUNT
} arming_gate_test_state_t;

/* Bits of a combination of the inputs */
#define PRE    1
#define ARM    2
#define ARM_OK 4
#define RUN_OK 8
#define GOOD   (ARM_OK | RUN_OK)
#define INPUTS 16

/* The inputs of a stage */
typedef struct {
    sc_t *sched;
    bool *pre_arm;
    bool *arm;
    bool *arm_criteria;
    bool *run_criteria;
    const arming_permit_t *out;
} arming_gate_test_t;

static const void *arming_gate_test_link(
    const char *name,
    lk_type_t expected)
{
    lk_type_t type = LK_TYPE_NULL;
    const void *value = lk_find(name, &type);

    return (type == expected) ? value : NULL;
}

/**
 * Loads the text as a stage; the schedules in it have the source sch_manual, which never triggers them
 */
static int arming_gate_test_load(
    const char *text)
{
    return test_disk_load(text, strlen(text));
}

/**
 * Runs a schedule once and waits for the end of the run
 */
static bool arming_gate_test_run(
    sc_t *sched)
{
    sc_timing_t before;
    sc_timing_t after;
    int i;

    sc_get_timing(sched, &before);
    sc_trigger(sched);
    for (i = 0; i < ARMING_GATE_TEST_WAIT_TICKS; i++) {
        sc_get_timing(sched, &after);
        if (after.runs != before.runs) {
            return after.runs == before.runs + 1;
        }
        rtos_delay(1);
    }
    return false;
}

/**
 * Runs the gate once with a combination of the inputs and returns whether it gives a permit; -1 without a run
 */
static int arming_gate_test_step(
    const arming_gate_test_t *test,
    unsigned int inputs)
{
    *test->pre_arm = (inputs & PRE) != 0;
    *test->arm = (inputs & ARM) != 0;
    *test->arm_criteria = (inputs & ARM_OK) != 0;
    *test->run_criteria = (inputs & RUN_OK) != 0;
    return arming_gate_test_run(test->sched) ? arming_is_valid(test->out) : -1;
}

static bool arming_gate_test_create(
    arming_gate_test_t *test)
{
    if (arming_gate_test_load(
            "begin ga 0.1\n"
            "sch ga_s 0\n"
            "mod - sch_manual ga_s 100\n"
            "var ga_pre bool false\n"
            "var ga_arm bool false\n"
            "var ga_arm_ok bool false\n"
            "var ga_run_ok bool false\n"
            "mod ga arming_gate ga_s @ga_pre @ga_arm @ga_arm_ok @ga_run_ok\n"
            "end ga\n") < 0) {
        return false;
    }
    test->sched = sc_get("ga_s");
    test->pre_arm = (bool *) param_get_value_ptr(param_get("ga_pre"));
    test->arm = (bool *) param_get_value_ptr(param_get("ga_arm"));
    test->arm_criteria = (bool *) param_get_value_ptr(param_get("ga_arm_ok"));
    test->run_criteria = (bool *) param_get_value_ptr(param_get("ga_run_ok"));
    test->out = arming_gate_test_link("ga.out", LK_TYPE_ARMING);
    return test->out != NULL;
}

/**
 * Brings the gate from any state to the given one
 */
static bool arming_gate_test_goto(
    const arming_gate_test_t *test,
    arming_gate_test_state_t state)
{
    static const unsigned int path[STATE_COUNT] = {0, GOOD, GOOD | PRE, GOOD | PRE | ARM};
    unsigned int i;
    int out = 0;

    for (i = 0; i <= state; i++) {
        out = arming_gate_test_step(test, path[i]);
    }
    return out == (state == ARMED);
}

/*
 * The next state for each state and each combination of the inputs, written from the specification of the gate
 * (nodeflight-fw#ecvv). The columns are: no switch, pre_arm, arm, both. The rows of a state are: arm_criteria false and
 * true, both with run_criteria true. Without run_criteria, every state goes to blocked.
 */
static const arming_gate_test_state_t arming_gate_test_next[STATE_COUNT][2][4] = {
    [BLOCKED] =
        {
            {READY, BLOCKED, BLOCKED, BLOCKED},
            {READY, BLOCKED, BLOCKED, BLOCKED},
        },
    [READY] =
        {
            {READY, PRE_ARMED, BLOCKED, BLOCKED},
            {READY, PRE_ARMED, BLOCKED, BLOCKED},
        },
    [PRE_ARMED] =
        {
            {READY, PRE_ARMED, BLOCKED, BLOCKED},
            {READY, PRE_ARMED, BLOCKED, ARMED},
        },
    [ARMED] =
        {
            {BLOCKED, BLOCKED, ARMED, ARMED},
            {BLOCKED, BLOCKED, ARMED, ARMED},
        },
};

static arming_gate_test_state_t arming_gate_test_expected(
    arming_gate_test_state_t state,
    unsigned int inputs)
{
    if (!(inputs & RUN_OK)) {
        return BLOCKED;
    }
    return arming_gate_test_next[state][(inputs & ARM_OK) != 0][inputs & (PRE | ARM)];
}

static const arming_gate_state_t arming_gate_test_states[STATE_COUNT] = {
    [BLOCKED] = ARMING_GATE_BLOCKED,
    [READY] = ARMING_GATE_READY,
    [PRE_ARMED] = ARMING_GATE_PRE_ARMED,
    [ARMED] = ARMING_GATE_ARMED,
};

static arming_gate_inputs_t arming_gate_test_inputs(
    unsigned int inputs)
{
    return (arming_gate_inputs_t) {
        .pre_arm = (inputs & PRE) != 0,
        .arm = (inputs & ARM) != 0,
        .arm_criteria = (inputs & ARM_OK) != 0,
        .run_criteria = (inputs & RUN_OK) != 0,
    };
}

/* All 16 combinations from all 4 states, by the state itself */
TEST arming_gate_test_table(
    void)
{
    int state;
    unsigned int inputs;

    for (state = BLOCKED; state < STATE_COUNT; state++) {
        for (inputs = 0; inputs < INPUTS; inputs++) {
            ASSERT_EQ_FMT(
                (unsigned int) arming_gate_test_states[arming_gate_test_expected(state, inputs)],
                (unsigned int) arming_gate_next(arming_gate_test_states[state], arming_gate_test_inputs(inputs)),
                "%#x");
        }
    }
    PASS();
}

/* The same through the module, by its permits */
TEST arming_gate_test_table_module(
    const arming_gate_test_t *test)
{
    int state;
    unsigned int inputs;

    for (state = BLOCKED; state < STATE_COUNT; state++) {
        for (inputs = 0; inputs < INPUTS; inputs++) {
            arming_gate_test_state_t expected = arming_gate_test_expected(state, inputs);
            int out;

            ASSERT(arming_gate_test_goto(test, state));
            out = arming_gate_test_step(test, inputs);
            ASSERT_EQ_FMT((int) (expected == ARMED), out, "%d");
            /* The three states without a permit differ in what follows: only pre-armed arms by both inputs at once, and
             * from ready, pre_arm comes first */
            if (expected == PRE_ARMED) {
                ASSERT_EQ(1, arming_gate_test_step(test, GOOD | PRE | ARM));
            } else if (expected != ARMED) {
                ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE));
                ASSERT_EQ_FMT((int) (expected == READY), arming_gate_test_step(test, GOOD | PRE | ARM), "%d");
            }
        }
    }
    PASS();
}

/*
 * Random inputs against the rule: armed only after a run with both switches off, then runs with pre_arm alone, then arm
 * with arm_criteria true, with run_criteria true all the time
 */
TEST arming_gate_test_random(
    const arming_gate_test_t *test)
{
    prng_t prng;
    /* Steps of the rule done: 0 none, 1 both off, 2 pre_arm, 3 arm */
    int done = 0;
    int armed = 0;
    int refused = 0;
    int i;

    prng_init(&prng, 1);
    ASSERT_EQ(0, arming_gate_test_step(test, 0));
    for (i = 0; i < 10000; i++) {
        /* Half of the runs follow the sequence, else the gate is seldom armed; a quarter of them without arm_criteria */
        static const unsigned int follow[] = {0, PRE, PRE | ARM, PRE | ARM};
        uint32_t random = prng_get(&prng);
        unsigned int inputs = (random & 0x100) ? ((random & 0x600) ? GOOD : RUN_OK) | follow[done] : random % INPUTS;
        unsigned int switches = inputs & (PRE | ARM);

        if (!(inputs & RUN_OK)) {
            done = 0;
        } else if (done == 3) {
            done = (inputs & ARM) ? 3 : 0;
        } else if (switches == 0) {
            done = 1;
        } else if (done == 2 && switches == (PRE | ARM)) {
            done = (inputs & ARM_OK) ? 3 : 0;
            refused += done == 0;
        } else if (done != 0 && switches == PRE) {
            done = 2;
        } else {
            done = 0;
        }
        ASSERT_EQ_FMT((int) (done == 3), arming_gate_test_step(test, inputs), "%d");
        armed += done == 3;
    }
    /* Both cases have been met often */
    ASSERT_GT(armed, 200);
    ASSERT_GT(refused, 50);
    PASS();
}

/**
 * Checks that the gate is blocked: nothing arms it but the whole sequence, which it does at the end
 */
static enum greatest_test_res arming_gate_test_needs_sequence(
    const arming_gate_test_t *test)
{
    /* arm switched again, the switches held, and pre_arm switched again. pre_arm alone comes first: a gate that is
     * wrongly ready goes to pre-armed by it, and one that is wrongly pre-armed stays so */
    static const unsigned int partial[] = {PRE, PRE | ARM, PRE | ARM, ARM, PRE | ARM, PRE, PRE | ARM};
    unsigned int i;

    for (i = 0; i < sizeof(partial) / sizeof(partial[0]); i++) {
        ASSERT_EQ(0, arming_gate_test_step(test, GOOD | partial[i]));
    }
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE));
    ASSERT_EQ(1, arming_gate_test_step(test, GOOD | PRE | ARM));
    PASS();
}

/* An arming that a criterion refuses: the criterion turns true with the switches still on, and nothing starts */
TEST arming_gate_test_refused(
    const arming_gate_test_t *test)
{
    static const unsigned int refused[] = {RUN_OK, ARM_OK, 0};
    unsigned int i;

    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        ASSERT(arming_gate_test_goto(test, PRE_ARMED));
        ASSERT_EQ(0, arming_gate_test_step(test, refused[i] | PRE | ARM));
        CHECK_CALL(arming_gate_test_needs_sequence(test));
    }
    /* arm without pre_arm, and both in the same run */
    ASSERT(arming_gate_test_goto(test, READY));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | ARM));
    CHECK_CALL(arming_gate_test_needs_sequence(test));
    ASSERT(arming_gate_test_goto(test, READY));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE | ARM));
    CHECK_CALL(arming_gate_test_needs_sequence(test));
    /* pre_arm off in the run in which arm turns on */
    ASSERT(arming_gate_test_goto(test, PRE_ARMED));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | ARM));
    CHECK_CALL(arming_gate_test_needs_sequence(test));
    PASS();
}

/**
 * arm_criteria counts only in the run in which arm turns on, and pre_arm not after it
 *
 * @verifies nffwfun-arm-7@1
 */
TEST arming_gate_test_arm_criteria(
    const arming_gate_test_t *test)
{
    int i;

    /* False in all the runs before */
    ASSERT_EQ(0, arming_gate_test_step(test, 0));
    ASSERT_EQ(0, arming_gate_test_step(test, RUN_OK));
    ASSERT_EQ(0, arming_gate_test_step(test, RUN_OK | PRE));
    ASSERT_EQ(1, arming_gate_test_step(test, GOOD | PRE | ARM));
    /* And in flight, also with pre_arm off */
    for (i = 0; i < 3; i++) {
        ASSERT_EQ(1, arming_gate_test_step(test, RUN_OK | PRE | ARM));
        ASSERT_EQ(1, arming_gate_test_step(test, RUN_OK | ARM));
        ASSERT_EQ(1, arming_gate_test_step(test, GOOD | ARM));
    }
    PASS();
}

/* One run without run_criteria is enough in each state, and a disarm by the switch needs the sequence as well */
TEST arming_gate_test_disarm(
    const arming_gate_test_t *test)
{
    static const unsigned int held[STATE_COUNT] = {0, 0, PRE, PRE | ARM};
    int state;

    for (state = PRE_ARMED; state < STATE_COUNT; state++) {
        ASSERT(arming_gate_test_goto(test, state));
        ASSERT_EQ(0, arming_gate_test_step(test, ARM_OK | held[state]));
        CHECK_CALL(arming_gate_test_needs_sequence(test));
    }
    /* pre_arm stays on after the disarm: arm does not arm again */
    ASSERT(arming_gate_test_goto(test, ARMED));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE));
    CHECK_CALL(arming_gate_test_needs_sequence(test));
    PASS();
}

/* From the load on, as with a transmitter that is on with its switches on: neither ready nor pre-armed */
TEST arming_gate_test_start(
    void)
{
    const arming_permit_t *both;
    const arming_permit_t *pre;
    bool *arm;
    sc_t *sched;

    ASSERT_EQ(
        0,
        arming_gate_test_load(
            "begin st 0.1\n"
            "sch st_s 0\n"
            "mod - sch_manual st_s 100\n"
            "var st_on bool true\n"
            "var st_arm bool false\n"
            "mod st_both arming_gate st_s @st_on @st_on @st_on @st_on\n"
            "mod st_pre arming_gate st_s @st_on @st_arm @st_on @st_on\n"
            "end st\n"));
    both = arming_gate_test_link("st_both.out", LK_TYPE_ARMING);
    pre = arming_gate_test_link("st_pre.out", LK_TYPE_ARMING);
    arm = (bool *) param_get_value_ptr(param_get("st_arm"));
    sched = sc_get("st_s");
    ASSERT(both != NULL && pre != NULL);
    ASSERT_FALSE(arming_is_valid(both));
    ASSERT_FALSE(arming_is_valid(pre));
    ASSERT(arming_gate_test_run(sched));
    ASSERT_FALSE(arming_is_valid(both));
    *arm = true;
    ASSERT(arming_gate_test_run(sched));
    ASSERT_FALSE(arming_is_valid(both));
    ASSERT_FALSE(arming_is_valid(pre));
    PASS();
}

/* A line of the gate from before arm_criteria, with one input less, does not load */
TEST arming_gate_test_missing_input(
    void)
{
    ASSERT_EQ(
        -1,
        arming_gate_test_load(
            "begin mi 0.1\n"
            "sch mi_s 0\n"
            "mod - sch_manual mi_s 100\n"
            "var mi_on bool false\n"
            "mod mi arming_gate mi_s @mi_on @mi_on @mi_on\n"
            "end mi\n"));
    PASS();
}

/**
 * Lets the schedules stand still, with the inputs of the last run
 */
static void arming_gate_test_dropout(
    uint32_t ms)
{
    model_time_set((model_time_t) {.us = model_time_now().us + ms * UINT64_C(1000)});
}

/* The schedule stops 1 ms shorter than a permit lives: the consumers have not stopped, and the gate stays armed */
TEST arming_gate_test_dropout_short(
    const arming_gate_test_t *test)
{
    int i;

    ASSERT(arming_gate_test_goto(test, ARMED));
    /* Together longer than the life of a permit: each run issues a new one */
    for (i = 0; i < 4; i++) {
        arming_gate_test_dropout(ARMING_LIFETIME_MS - 1);
        ASSERT(arming_is_valid(test->out));
        ASSERT_EQ(1, arming_gate_test_step(test, GOOD | ARM));
    }
    PASS();
}

/* The schedule stops longer: the consumers have stopped, and start again only after the whole sequence */
TEST arming_gate_test_dropout_long(
    const arming_gate_test_t *test)
{
    static const unsigned int held[] = {GOOD | ARM, GOOD | PRE | ARM, GOOD | PRE, PRE | ARM};
    unsigned int i;

    for (i = 0; i < sizeof(held) / sizeof(held[0]); i++) {
        ASSERT(arming_gate_test_goto(test, ARMED));
        arming_gate_test_dropout(ARMING_LIFETIME_MS);
        ASSERT_FALSE(arming_is_valid(test->out));
        ASSERT_EQ(0, arming_gate_test_step(test, held[i]));
        /* Pre-arm alone is not enough, both inputs have to go off */
        ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE));
        ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE | ARM));
        ASSERT_EQ(0, arming_gate_test_step(test, GOOD));
        ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE));
        ASSERT_EQ(1, arming_gate_test_step(test, GOOD | PRE | ARM));
    }

    /* Switched off in the meantime: the first run counts as the start of the sequence */
    ASSERT(arming_gate_test_goto(test, ARMED));
    arming_gate_test_dropout(ARMING_LIFETIME_MS);
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE));
    ASSERT_EQ(1, arming_gate_test_step(test, GOOD | PRE | ARM));
    PASS();
}

/* Pre-armed and ready do not outlast it either: a switch that goes on in the meantime does not arm */
TEST arming_gate_test_dropout_before_arming(
    const arming_gate_test_t *test)
{
    ASSERT(arming_gate_test_goto(test, PRE_ARMED));
    arming_gate_test_dropout(ARMING_LIFETIME_MS - 1);
    ASSERT_EQ(1, arming_gate_test_step(test, GOOD | PRE | ARM));

    ASSERT(arming_gate_test_goto(test, PRE_ARMED));
    arming_gate_test_dropout(ARMING_LIFETIME_MS);
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE | ARM));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE | ARM));

    ASSERT(arming_gate_test_goto(test, READY));
    arming_gate_test_dropout(ARMING_LIFETIME_MS);
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE));
    ASSERT_EQ(0, arming_gate_test_step(test, GOOD | PRE | ARM));
    PASS();
}

/* An overwritten permit disarms the consumers only until the next run */
TEST arming_gate_test_overwritten_permit(
    const arming_gate_test_t *test)
{
    ASSERT(arming_gate_test_goto(test, ARMED));
    arming_revoke((arming_permit_t *) test->out);
    ASSERT_FALSE(arming_is_valid(test->out));
    ASSERT_EQ(1, arming_gate_test_step(test, GOOD | ARM));
    PASS();
}

/* The limit, also across 2^32 ms, and a stop of 2^32 ms, which is 49.7 days */
TEST arming_gate_test_late(
    void)
{
    /* In milliseconds */
    static const uint32_t last_runs[] = {0, 12345678, 0x7fffffff, 0xffffff38, 0xffffff9c, 0xffffffff};
    const uint64_t lifetime = ARMING_LIFETIME_MS;
    unsigned int i;

    for (i = 0; i < sizeof(last_runs) / sizeof(last_runs[0]); i++) {
        model_time_t last_run = {.us = (uint64_t) last_runs[i] * 1000};

        ASSERT_FALSE(arming_gate_is_late(last_run, last_run));
        ASSERT_FALSE(arming_gate_is_late(last_run, (model_time_t) {.us = last_run.us + lifetime * 1000 - 1}));
        ASSERT(arming_gate_is_late(last_run, (model_time_t) {.us = last_run.us + lifetime * 1000}));
        ASSERT(arming_gate_is_late(last_run, (model_time_t) {.us = last_run.us + UINT64_C(0x80000000) * 1000}));
        ASSERT(arming_gate_is_late(last_run, (model_time_t) {.us = last_run.us + UINT64_C(0x100000000) * 1000}));
    }
    PASS();
}

/**
 * Checks that a gate goes on from a wrong value as from blocked, with each combination of the inputs. So it needs the
 * whole sequence, and gives no permit in the next run.
 */
static bool arming_gate_test_is_blocked(
    uint32_t value)
{
    unsigned int inputs;

    for (inputs = 0; inputs < INPUTS; inputs++) {
        arming_gate_state_t next = arming_gate_next((arming_gate_state_t) value, arming_gate_test_inputs(inputs));

        if (next != arming_gate_test_states[arming_gate_test_expected(BLOCKED, inputs)]) {
            return false;
        }
    }
    return true;
}

/* One, two or three wrong bits in each state */
TEST arming_gate_test_bit_errors(
    void)
{
    unsigned int i;
    int a;
    int b;
    int c;

    /* The whole word is the state, also where the compiler takes the smallest type for an enum */
    ASSERT_EQ(sizeof(uint32_t), sizeof(arming_gate_state_t));
    for (i = 0; i < STATE_COUNT; i++) {
        /* a == b == c is one wrong bit, a == b two */
        for (a = 0; a < 32; a++) {
            for (b = a; b < 32; b++) {
                for (c = b; c < 32; c++) {
                    uint32_t error = UINT32_C(1) << a | UINT32_C(1) << b | UINT32_C(1) << c;

                    ASSERT(arming_gate_test_is_blocked((uint32_t) arming_gate_test_states[i] ^ error));
                }
            }
        }
    }
    PASS();
}

/* Values that are in a memory by mistake */
TEST arming_gate_test_wrong_values(
    void)
{
    prng_t prng;
    uint32_t i;

    for (i = 0; i <= UINT16_MAX; i++) {
        /* Small numbers, also negative or in the upper half, and repeated bytes and half-words */
        ASSERT(arming_gate_test_is_blocked(i));
        ASSERT(arming_gate_test_is_blocked(~i));
        ASSERT(arming_gate_test_is_blocked(i << 16));
        ASSERT(arming_gate_test_is_blocked(i << 16 | i));
    }
    prng_init(&prng, 2);
    for (i = 0; i < 1000000; i++) {
        ASSERT(arming_gate_test_is_blocked(prng_get(&prng)));
    }
    PASS();
}

/* The converter shows the permit, also that it expires when the schedule of its producer stops */
TEST arming_gate_test_to_bool(
    void)
{
    const bool *shown;
    sc_t *sched;

    ASSERT_EQ(
        0,
        arming_gate_test_load(
            "begin tb 0.1\n"
            "sch tb_s 0\n"
            "mod - sch_manual tb_s 100\n"
            "mod tb_always arming_always tb_s\n"
            "sch tb_r 0\n"
            "mod - sch_manual tb_r 100\n"
            "mod tb arming_to_bool tb_r tb_always.out\n"
            "end tb\n"));
    shown = arming_gate_test_link("tb.out", LK_TYPE_BOOL);
    sched = sc_get("tb_r");
    ASSERT(shown != NULL && !*shown);
    /* No permit before the first run of arming_always */
    ASSERT(arming_gate_test_run(sched));
    ASSERT_FALSE(*shown);
    ASSERT(arming_gate_test_run(sc_get("tb_s")));
    ASSERT(arming_gate_test_run(sched));
    ASSERT(*shown);
    arming_gate_test_dropout(ARMING_LIFETIME_MS);
    ASSERT(arming_gate_test_run(sched));
    ASSERT_FALSE(*shown);
    ASSERT(arming_gate_test_run(sc_get("tb_s")));
    ASSERT(arming_gate_test_run(sched));
    ASSERT(*shown);
    PASS();
}

TEST arming_gate_test_from_bool(
    void)
{
    const arming_permit_t *out;
    bool *in;
    sc_t *sched;
    int i;

    ASSERT_EQ(
        0,
        arming_gate_test_load(
            "begin fb 0.1\n"
            "sch fb_s 0\n"
            "mod - sch_manual fb_s 100\n"
            "var fb_in bool true\n"
            "mod fb arming_from_bool fb_s @fb_in\n"
            "end fb\n"));
    out = arming_gate_test_link("fb.out", LK_TYPE_ARMING);
    in = (bool *) param_get_value_ptr(param_get("fb_in"));
    sched = sc_get("fb_s");
    ASSERT(out != NULL && !arming_is_valid(out));
    for (i = 0; i < 4; i++) {
        *in = i % 2 == 0;
        ASSERT(arming_gate_test_run(sched));
        ASSERT_EQ(*in, arming_is_valid(out));
    }
    PASS();
}

static char arming_gate_test_warnings[256];
/* Number of the last mark of arming_gate_test_log_wait() that came to the output */
static volatile unsigned int arming_gate_test_log_mark;

static void arming_gate_test_log(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    size_t len = strlen(arming_gate_test_warnings);
    unsigned int mark;

    if (sscanf(message, "mark %u", &mark) == 1) {
        arming_gate_test_log_mark = mark;
    } else if (strstr(message, "[arming warning]: ") == message) {
        snprintf(&arming_gate_test_warnings[len], sizeof(arming_gate_test_warnings) - len, "%s\n", message);
    }
}

/**
 * Waits until the log task has written all lines so far. A full log drops a mark, so it goes out again
 */
static bool arming_gate_test_log_wait(
    void)
{
    static unsigned int mark;
    int i;

    mark++;
    for (i = 0; i < ARMING_GATE_TEST_WAIT_TICKS && arming_gate_test_log_mark != mark; i++) {
        log_println("mark %u", mark);
        rtos_delay(1);
    }
    return arming_gate_test_log_mark == mark;
}

/**
 * Each load warns of each source of a permit without the sequence, by its name, and not of the gate
 *
 * @verifies nffwfun-arm-6@1
 */
TEST arming_gate_test_warning(
    void)
{
    static log_output_t output;
    char cfg[512];
    int i;

    log_register(&output, arming_gate_test_log, NULL);
    for (i = 0; i < 2; i++) {
        /* A schedule stays with its source, so each load has its own */
        snprintf(
            cfg,
            sizeof(cfg),
            "begin wa 0.1\n"
            "sch wa%d 0\n"
            "mod - sch_manual wa%d 100\n"
            "var wa_in bool false\n"
            "mod wa_gate arming_gate wa%d @wa_in @wa_in @wa_in @wa_in\n"
            "mod wa_always arming_always wa%d\n"
            "mod wa_bool arming_from_bool wa%d @wa_in\n"
            "mod - arming_always wa%d\n"
            "end wa\n",
            i,
            i,
            i,
            i,
            i,
            i);
        ASSERT(arming_gate_test_log_wait());
        arming_gate_test_warnings[0] = '\0';
        ASSERT_EQ(0, arming_gate_test_load(cfg));
        ASSERT(arming_gate_test_log_wait());
        ASSERT_STR_EQ(
            "[arming warning]: Permit at all times: wa_always\n"
            "[arming warning]: Permit without sequence: wa_bool\n"
            "[arming warning]: Permit at all times: -\n",
            arming_gate_test_warnings);
    }
    PASS();
}

/*
 * The graph of docs/modules/arming.md, "Arming gate", with parameters in place of the receiver: ch5 arm, ch6 pre-arm,
 * ch3 throttle
 */
TEST arming_gate_test_example(
    void)
{
    const arming_permit_t *out;
    float *ch3;
    float *ch5;
    float *ch6;
    bool *failsafe;
    sc_t *sched;

    ASSERT_EQ(
        0,
        arming_gate_test_load(
            "begin ex 0.1\n"
            "sch radio 2\n"
            "mod - sch_manual radio 100\n"
            "var ch3 float -1\n"
            "var ch5 float -1\n"
            "var ch6 float -1\n"
            "var failsafe bool false\n"
            "mod sw_arm threshold_f radio @ch5 0 0.2\n"
            "mod sw_pre threshold_f radio @ch6 0 0.2\n"
            "mod thr_up threshold_f radio @ch3 -0.95 0.02\n"
            "mod thr_low not_b radio thr_up.out\n"
            "mod link_ok not_b radio @failsafe\n"
            "mod gate arming_gate radio sw_pre.out sw_arm.out thr_low.out link_ok.out\n"
            "end ex\n"));
    out = arming_gate_test_link("gate.out", LK_TYPE_ARMING);
    ch3 = (float *) param_get_value_ptr(param_get("ch3"));
    ch5 = (float *) param_get_value_ptr(param_get("ch5"));
    ch6 = (float *) param_get_value_ptr(param_get("ch6"));
    failsafe = (bool *) param_get_value_ptr(param_get("failsafe"));
    sched = sc_get("radio");
    ASSERT(out != NULL);

#define STEP(_ch3, _ch6, _ch5, _failsafe, _armed)  \
    do {                                           \
        *ch3 = (_ch3);                             \
        *ch6 = (_ch6);                             \
        *ch5 = (_ch5);                             \
        *failsafe = (_failsafe);                   \
        ASSERT(arming_gate_test_run(sched));       \
        ASSERT_EQ((_armed), arming_is_valid(out)); \
    } while (0)

    /* The sequence, then the throttle is free */
    STEP(-1, -1, -1, false, false);
    STEP(-1, 1, -1, false, false);
    STEP(-1, 1, 1, false, true);
    STEP(1, 1, 1, false, true);
    STEP(1, -1, 1, false, true);
    /* A failsafe in flight disarms; the switches do not arm again when it ends */
    STEP(1, 1, 1, true, false);
    STEP(1, 1, 1, false, false);
    STEP(-1, 1, 1, false, false);
    /* Not with the throttle up, also not when it goes down later */
    STEP(0, -1, -1, false, false);
    STEP(0, 1, -1, false, false);
    STEP(0, 1, 1, false, false);
    STEP(-1, 1, 1, false, false);
    STEP(-1, 1, -1, false, false);
    STEP(-1, 1, 1, false, false);
    /* A throttle that goes up between pre-arm and arm */
    STEP(-1, -1, -1, false, false);
    STEP(-1, 1, -1, false, false);
    STEP(0, 1, 1, false, false);
    /* The whole sequence again */
    STEP(-1, -1, -1, false, false);
    STEP(-1, 1, -1, false, false);
    STEP(-1, 1, 1, false, true);
    STEP(-1, 1, -1, false, false);
#undef STEP
    PASS();
}

SUITE(arming_gate_suite)
{
    static arming_gate_test_t test;

    model_time_simulate();
    if (!arming_gate_test_create(&test)) {
        fprintf(stderr, "[test error]: Cannot load gate\n");
        exit(EXIT_FAILURE);
    }
    RUN_TEST(arming_gate_test_table);
    RUN_TESTp(arming_gate_test_table_module, &test);
    RUN_TESTp(arming_gate_test_random, &test);
    RUN_TESTp(arming_gate_test_refused, &test);
    RUN_TESTp(arming_gate_test_arm_criteria, &test);
    RUN_TESTp(arming_gate_test_disarm, &test);
    RUN_TEST(arming_gate_test_start);
    RUN_TEST(arming_gate_test_missing_input);
    RUN_TESTp(arming_gate_test_dropout_short, &test);
    RUN_TESTp(arming_gate_test_dropout_long, &test);
    RUN_TESTp(arming_gate_test_dropout_before_arming, &test);
    RUN_TESTp(arming_gate_test_overwritten_permit, &test);
    RUN_TEST(arming_gate_test_late);
    RUN_TEST(arming_gate_test_bit_errors);
    RUN_TEST(arming_gate_test_wrong_values);
    RUN_TEST(arming_gate_test_to_bool);
    RUN_TEST(arming_gate_test_from_bool);
    RUN_TEST(arming_gate_test_warning);
    RUN_TEST(arming_gate_test_example);
}

GREATEST_MAIN_DEFS();

static void arming_gate_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(arming_gate_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, arming_gate_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
