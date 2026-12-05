/* sim/cli/sim_main.c: command line of the simulator (docs/SIM_SPEC.md S-32). A host tool (file I/O); the simulator
 * itself is the pure library sim/src.
 *
 *   sim --scenario <id> --seed <n> --policy {full,readiness_only} --out <trace> [--crash <point> {kill|power}] [--sweep]
 *       [--tick-us <n>]   (TICK period for the S-38 window analysis only; default 5000)
 *   sim --campaign --seeds <a>..<b> --steps <n> --policy {full,readiness_only} [--out <summary>]
 *   sim --list
 *
 * Manifests are read from sim/manifests/ (run from the repository root, or set --manifests DIR). Exit 0 only if the
 * run (every run of a campaign) ended normally with no invariant FAIL; 1 otherwise; 2 on a usage error. */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim.h"

static sim_t SIM;
static char TR[1 << 24];
static core_manifest_t MAN[SIM_MF_COUNT];

static int usage(void)
{
    fprintf(stderr, "usage: sim --scenario <id> --seed <n> --policy {full,readiness_only} --out <trace> "
                    "[--crash <point> {kill|power}] [--sweep] [--tick-us N] [--manifests DIR]\n"
                    "       sim --campaign --seeds <a>..<b> --steps <n> --policy {full,readiness_only} "
                    "[--out <summary>] [--manifests DIR]\n"
                    "       sim --list\n");
    return 2;
}

static int parse_u64(const char *s, uint64_t *v)
{
    char *e;
    if (!s || !*s || *s == '-')
        return 0;
    *v = strtoull(s, &e, 10);
    return *e == '\0';
}

static int load_manifests(const char *dir)
{
    static uint8_t buf[8192];
    char path[1024];
    uint32_t i;
    for (i = 0; i < SIM_MF_COUNT; i++) {
        FILE *f;
        size_t len;
        int rc;
        snprintf(path, sizeof path, "%s/%s", dir, sim_manifest_file[i]);
        f = fopen(path, "rb");
        if (!f) {
            fprintf(stderr, "sim: cannot read %s\n", path);
            return 0;
        }
        len = fread(buf, 1, sizeof buf, f);
        fclose(f);
        rc = sim_load_manifest(buf, len, &MAN[i]);
        if (rc != MF_OK) {
            fprintf(stderr, "sim: %s: %s\n", path, mf_err_name(rc));
            return 0;
        }
    }
    return 1;
}

static int write_file(const char *path, const char *text, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(text, 1, len, f) != len) {
        if (f)
            fclose(f);
        fprintf(stderr, "sim: cannot write %s\n", path);
        return 0;
    }
    return fclose(f) == 0;
}

int main(int argc, char **argv)
{
    const char *scenario = NULL, *out = NULL, *crash_point = NULL, *crash_kind = NULL, *dir = "sim/manifests";
    uint64_t seed = 0, a = 0, b = 0, steps = 0, tick_us = 0;
    int have_seed = 0, campaign = 0, list = 0, have_seeds = 0, have_steps = 0, sweep = 0, i;
    uint32_t policy = 99;
    sim_result_t r;
    for (i = 1; i < argc; i++) {
        const char *o = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(o, "--scenario") && v)
            scenario = argv[++i];
        else if (!strcmp(o, "--seed") && v) {
            if (!parse_u64(argv[++i], &seed))
                return usage();
            have_seed = 1;
        } else if (!strcmp(o, "--policy") && v) {
            i++;
            if (!strcmp(v, "full"))
                policy = CORE_POLICY_FULL;
            else if (!strcmp(v, "readiness_only"))
                policy = CORE_POLICY_READINESS_ONLY;
            else
                return usage();
        } else if (!strcmp(o, "--out") && v)
            out = argv[++i];
        else if (!strcmp(o, "--crash") && v && i + 2 < argc) {
            crash_point = argv[++i];
            crash_kind = argv[++i];
        } else if (!strcmp(o, "--manifests") && v)
            dir = argv[++i];
        else if (!strcmp(o, "--tick-us") && v) {
            if (!parse_u64(argv[++i], &tick_us) || tick_us == 0 || tick_us > 1000000)
                return usage();
        } else if (!strcmp(o, "--sweep"))
            sweep = 1;
        else if (!strcmp(o, "--campaign"))
            campaign = 1;
        else if (!strcmp(o, "--list"))
            list = 1;
        else if (!strcmp(o, "--seeds") && v) {
            const char *dots = strstr(v, "..");
            char lo[32];
            i++;
            if (!dots || (size_t)(dots - v) >= sizeof lo)
                return usage();
            memcpy(lo, v, (size_t)(dots - v));
            lo[dots - v] = '\0';
            if (!parse_u64(lo, &a) || !parse_u64(dots + 2, &b) || b < a)
                return usage();
            have_seeds = 1;
        } else if (!strcmp(o, "--steps") && v) {
            if (!parse_u64(argv[++i], &steps) || steps == 0)
                return usage();
            have_steps = 1;
        } else
            return usage();
    }
    if (list) {
        uint32_t k;
        for (k = 0; sim_scenario_id(k); k++)
            printf("%s\n", sim_scenario_id(k));
        return 0;
    }
    if (policy > CORE_POLICY_READINESS_ONLY || !load_manifests(dir))
        return policy > CORE_POLICY_READINESS_ONLY ? usage() : 1;
    if (campaign) {
        uint64_t s, runs = 0, fails = 0, pwus = 0, errors = 0;
        FILE *f = stdout;
        if (!have_seeds || !have_steps || scenario || have_seed || sweep || tick_us)
            return usage();
        if (out && !(f = fopen(out, "w"))) {
            fprintf(stderr, "sim: cannot write %s\n", out);
            return 1;
        }
        for (s = a;; s++) {
            sim_setup_t su;
            int rc;
            char id[40];
            sim_campaign_setup(s, steps, &su);
            snprintf(id, sizeof id, "campaign-%" PRIu64, s);
            rc = sim_run(&SIM, id, &su, MAN, s, policy, TR, sizeof TR, &r);
            fprintf(f, "seed=%" PRIu64 " end=%s steps=%" PRIu64 " fail=%u ne=%u pwu=%u digest=0x%016" PRIx64 "%s%s\n",
                    s, core_state_name(r.state), r.steps, r.inv_fail, r.inv_ne, r.inv_pwu, r.digest, rc ? " error=" : "",
                    rc ? sim_err_name(rc) : "");
            runs++;
            fails += r.inv_fail ? 1u : 0u;
            pwus += r.inv_pwu ? 1u : 0u; /* Q-44: counted apart, never as pass */
            errors += rc ? 1u : 0u;
            if (s == b)
                break;
        }
        fprintf(f, "# campaign seeds=%" PRIu64 "..%" PRIu64 " steps=%" PRIu64 " policy=%s runs=%" PRIu64
                   " runs_with_fail=%" PRIu64 " runs_with_pass_with_unknown=%" PRIu64 " errors=%" PRIu64 "\n",
                a, b, steps, policy ? "readiness_only" : "full", runs, fails, pwus, errors);
        if (out)
            fclose(f);
        return fails || errors ? 1 : 0;
    }
    if (!scenario || !have_seed || !out)
        return usage();
    {
        sim_setup_t su;
        int rc;
        if (!sim_scenario(scenario, &su)) {
            fprintf(stderr, "sim: unknown scenario %s (sim --list)\n", scenario);
            return 2;
        }
        su.sweep = (uint32_t)sweep;
        su.tick_us = (int64_t)tick_us;
        if (crash_point && !sim_crash_parse(crash_point, crash_kind, &su.crash)) {
            fprintf(stderr, "sim: bad crash point %s %s\n", crash_point, crash_kind);
            return 2;
        }
        rc = sim_run(&SIM, scenario, &su, MAN, seed, policy, TR, sizeof TR, &r);
        if (!write_file(out, TR, strlen(TR)))
            return 1;
        printf("sim: scenario=%s seed=%" PRIu64 " end=%s steps=%" PRIu64 " inv pass=%u fail=%u ne=%u pwu=%u "
               "result=%s digest=0x%016" PRIx64 "\n",
               scenario, seed, core_state_name(r.state), r.steps, r.inv_pass, r.inv_fail, r.inv_ne, r.inv_pwu, sim_err_name(rc),
               r.digest);
        return rc || r.inv_fail ? 1 : 0;
    }
}
