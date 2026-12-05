/* parse/tests/test_manifest.c: one positive and one negative test per rule M-1 … M-23 of docs/MANIFEST_FORMAT.md.
 * Inputs are built from one base manifest by text replacement; expected offsets are computed from the input text. */
#include <stdio.h>
#include <string.h>

#include "ballast_manifest.h"
#include "th.h"

#define CPUS13 0xAu /* allowed candidate CPUs {1, 3} (config/functions.json) */

static const char BASE[] =
    "{\"update_id\": \"upd-1\", \"service\": \"telematics-agent\","
    " \"version\": {\"from\": \"1.4.0\", \"to\": \"1.5.0\"},"
    " \"package\": {\"file\": \"@PACKAGE_FILE@\", \"sha256\": \"@PACKAGE_SHA256@\", \"image_ref\": \"local/ta:1.5.0\"},"
    " \"target\": {\"ecu_id\": \"dc-sim-01\", \"arch\": \"x86_64\", \"qnx\": \"8.0.5\", \"baseline\": \"ballast-ref-1\"},"
    " \"requires\": {\"running_version\": \"1.4.0\", \"vehicle_mode\": [\"PARKED\", \"DRIVE\"]},"
    " \"placement\": {\"cpu_affinity\": [3], \"priority_cap\": 60,"
    " \"security_context\": {\"run_as_user\": 10, \"run_as_group\": 10}},"
    " \"readiness\": {\"port\": 18080, \"path\": \"/health\", \"probe_timeout_ms\": 2000, \"readiness_timeout_s\": 30},"
    " \"policy\": {\"window_ms\": 1000, \"precondition_timeout_s\": 120, \"precondition_recheck\": [\"START\", \"PROMOTE\"],"
    " \"hold_down_s\": 10, \"rollback_window_s\": 60, \"evidence_timeout_s\": 30, \"watch_evidence_timeout_s\": 5}}\n";

static char buf[8192];
static size_t blen;
static mf_manifest_t M;
static size_t off;

/* buf := BASE with the first occurrence of `from` replaced by `to` (to may contain NUL bytes: tolen) */
static void sub_n(const char *from, const char *to, size_t tolen)
{
    const char *p = strstr(BASE, from);
    size_t a, fl = strlen(from);
    CK(p != NULL);
    if (!p) {
        blen = 0;
        return;
    }
    a = (size_t)(p - BASE);
    memcpy(buf, BASE, a);
    memcpy(buf + a, to, tolen);
    memcpy(buf + a + tolen, p + fl, strlen(p + fl));
    blen = a + tolen + strlen(p + fl);
}
static void sub(const char *from, const char *to) { sub_n(from, to, strlen(to)); }
static void base(void)
{
    blen = strlen(BASE);
    memcpy(buf, BASE, blen);
}
/* in the current buf: replace the first occurrence of `from` by `to` */
static void rep(const char *from, const char *to)
{
    char *p;
    size_t a, fl = strlen(from), tl = strlen(to);
    buf[blen] = '\0';
    p = strstr(buf, from);
    CK(p != NULL);
    if (!p)
        return;
    a = (size_t)(p - buf);
    memmove(p + tl, p + fl, blen - a - fl);
    memcpy(p, to, tl);
    blen = blen - fl + tl;
}
static int parse_mask(uint32_t mask)
{
    off = 99999;
    return mf_parse((const uint8_t *)buf, blen, mask, &M, &off);
}
static int parse(void) { return parse_mask(CPUS13); }
/* offset of the first occurrence of s in buf (after a substitution) */
static size_t at(const char *s)
{
    const char *p;
    buf[blen] = '\0';
    p = strstr(buf, s);
    CK(p != NULL);
    return p ? (size_t)(p - buf) : 0;
}
static int all_zero(const mf_manifest_t *m)
{
    const unsigned char *p = (const unsigned char *)m;
    size_t i;
    for (i = 0; i < sizeof *m; i++)
        if (p[i])
            return 0;
    return 1;
}
#define ERR(code, where) CK(parse() == (code) && off == (where))

/* ---- M-1 purity contract: output filled on success, zeroed on error; NULL arguments ---- */
static void M1_pos_parse_fills_output(void)
{
    base();
    CK(parse() == MF_OK);
    CK(strcmp(M.update_id, "upd-1") == 0 && strcmp(M.service, "telematics-agent") == 0);
    CK(strcmp(M.version_from, "1.4.0") == 0 && strcmp(M.version_to, "1.5.0") == 0);
    CK(strcmp(M.image_ref, "local/ta:1.5.0") == 0 && strcmp(M.baseline, "ballast-ref-1") == 0);
    CK(M.mode_mask == 6u && M.cpu_affinity == 3u && M.priority_cap == 60u && M.run_as_user == 10u);
    CK(M.port == 18080u && strcmp(M.path, "/health") == 0 && M.probe_timeout_ms == 2000u);
    CK(M.readiness_timeout_s == 30u && M.window_ms == 1000u && M.precondition_timeout_s == 120u);
    CK(M.recheck_mask == 3u && M.hold_down_s == 10u && M.rollback_window_s == 60u);
    CK(M.evidence_timeout_s == 30u && M.watch_evidence_timeout_s == 5u);
}
static void M1_neg_error_zeroes_output_and_null_args(void)
{
    sub("\"port\": 18080", "\"port\": 0");
    CK(parse() == MF_E_RANGE && all_zero(&M));
    base();
    CK(mf_parse(NULL, blen, CPUS13, &M, &off) == MF_E_ARG);
    CK(mf_parse((const uint8_t *)buf, blen, CPUS13, NULL, &off) == MF_E_ARG);
    CK(mf_parse((const uint8_t *)buf, blen, CPUS13, &M, NULL) == MF_OK); /* err_off may be NULL */
}
/* ---- M-2 allowed CPU mask is a parameter ---- */
static void M2_pos_allowed_mask_from_caller(void)
{
    base();
    CK(parse_mask(0x8u) == MF_OK && M.cpu_affinity == 3u);
}
static void M2_neg_cpu_outside_caller_mask(void)
{
    base();
    CK(parse_mask(0x2u) == MF_E_CPU && off == at("[3]"));
}
/* ---- M-3 size ---- */
static void M3_pos_exactly_max_size(void)
{
    base();
    while (blen < MF_INPUT_MAX)
        buf[blen++] = ' ';
    CK(parse() == MF_OK);
}
static void M3_neg_empty_and_too_long(void)
{
    blen = 0;
    ERR(MF_E_EMPTY, 0u);
    base();
    while (blen < MF_INPUT_MAX + 1u)
        buf[blen++] = ' ';
    ERR(MF_E_TOO_LONG, (size_t)MF_INPUT_MAX);
}
/* ---- M-4 encoding ---- */
static void M4_pos_tab_cr_lf_whitespace(void)
{
    sub(", \"service\"", ",\t\r\n\"service\"");
    CK(parse() == MF_OK);
}
static void M4_neg_non_ascii_and_control(void)
{
    sub("telematics-agent", "t\xc3\xa9lematics"); /* valid UTF-8, still refused */
    ERR(MF_E_NON_ASCII, at("\xc3"));
    sub("telematics-agent", "tele\x01matics");
    ERR(MF_E_CTRL, at("\x01"));
    sub("telematics-agent", "tele\x7fmatics");
    ERR(MF_E_CTRL, at("\x7f"));
    sub("telematics-agent", "\xff");
    ERR(MF_E_NON_ASCII, at("\xff"));
}
/* ---- M-5 grammar subset ---- */
static void M5_pos_subset_accepted(void)
{
    sub("\"priority_cap\": 60", "\"priority_cap\":60"); /* no whitespace at all is fine */
    CK(parse() == MF_OK && M.priority_cap == 60u);
}
static void M5_neg_literals_numbers_escapes_syntax(void)
{
    sub("\"priority_cap\": 60", "\"priority_cap\": true");
    ERR(MF_E_LITERAL, at("true"));
    sub("\"priority_cap\": 60", "\"priority_cap\": null");
    ERR(MF_E_LITERAL, at("null"));
    sub("\"priority_cap\": 60", "\"priority_cap\": -1");
    ERR(MF_E_NUM, at(": -1") + 2u);
    sub("\"priority_cap\": 60", "\"priority_cap\": 6.0");
    ERR(MF_E_NUM, at("6.0") + 1u);
    sub("\"priority_cap\": 60", "\"priority_cap\": 6e1");
    ERR(MF_E_NUM, at("6e1") + 1u);
    sub("\"priority_cap\": 60", "\"priority_cap\": 060");
    ERR(MF_E_NUM, at("060") + 1u);
    sub("telematics-agent", "tele\\\"matics");
    ERR(MF_E_ESCAPE, at("\\"));
    sub("\"service\": ", "\"service\" ");
    ERR(MF_E_SYNTAX, at("\"service\" ") + 10u);
    sub("\"watch_evidence_timeout_s\": 5}", "\"watch_evidence_timeout_s\": 5,}");
    ERR(MF_E_SYNTAX, at(",}") + 1u);
    sub("telematics-agent", "tele\tmatics"); /* a TAB inside a string is outside the string grammar */
    ERR(MF_E_SYNTAX, at("\t"));
}
/* ---- M-6 top level and trailing bytes ---- */
static void M6_pos_surrounding_whitespace(void)
{
    blen = 0;
    buf[blen++] = ' ';
    memcpy(buf + blen, BASE, strlen(BASE));
    blen += strlen(BASE);
    buf[blen++] = ' ';
    buf[blen++] = '\n';
    CK(parse() == MF_OK);
}
static void M6_neg_trailing_and_non_object(void)
{
    base();
    buf[blen++] = 'x';
    ERR(MF_E_TRAILING, blen - 1u);
    memcpy(buf, "[1]", 3);
    blen = 3;
    ERR(MF_E_TYPE, 0u);
    memcpy(buf, "   ", 3);
    ERR(MF_E_SYNTAX, 3u);
}
/* ---- M-7 depth ---- */
static void M7_pos_depth_three(void)
{
    base();
    CK(parse() == MF_OK && M.run_as_group == 10u); /* security_context is depth 3 */
}
static void M7_neg_depth_four(void)
{
    sub("\"run_as_user\": 10", "\"run_as_user\": {\"a\": 10}");
    ERR(MF_E_DEPTH, at("{\"a\""));
    sub("\"vehicle_mode\": [\"PARKED\", \"DRIVE\"]", "\"vehicle_mode\": [[\"PARKED\"]]");
    ERR(MF_E_DEPTH, at("[[") + 1u);
}
/* ---- M-8 string length ---- */
static void M8_pos_127_bytes(void)
{
    char s[200];
    memset(s, 'a', 127);
    s[127] = '\0';
    sub("local/ta:1.5.0", s);
    CK(parse() == MF_OK && strlen(M.image_ref) == 127u);
}
static void M8_neg_128_bytes(void)
{
    char s[200];
    memset(s, 'a', 128);
    s[128] = '\0';
    sub("local/ta:1.5.0", s);
    ERR(MF_E_STR_LONG, at("aaaa") + 127u);
}
/* ---- M-9 number size ---- */
static void M9_pos_largest_uint_reaches_field_rule(void)
{
    sub("\"probe_timeout_ms\": 2000", "\"probe_timeout_ms\": 1000000000");
    CK(parse() == MF_OK && M.probe_timeout_ms == 1000000000u);
    sub("\"probe_timeout_ms\": 2000", "\"probe_timeout_ms\": 4294967295");
    ERR(MF_E_RANGE, at("4294967295")); /* passes M-9, refused by the field range M-14 */
}
static void M9_neg_above_uint32(void)
{
    sub("\"probe_timeout_ms\": 2000", "\"probe_timeout_ms\": 4294967296");
    ERR(MF_E_NUM_RANGE, at("4294967296"));
    sub("\"probe_timeout_ms\": 2000", "\"probe_timeout_ms\": 99999999999999999999999");
    ERR(MF_E_NUM_RANGE, at("9999"));
}
/* ---- M-10 array count ---- */
static void M10_pos_four_elements_reach_field_rule(void)
{
    sub("[3]", "[1, 3, 1, 3]");
    ERR(MF_E_CPU, at("[1, 3")); /* four elements pass M-10; the CPU rule refuses them */
}
static void M10_neg_five_elements(void)
{
    sub("[3]", "[1, 3, 1, 3, 1]");
    ERR(MF_E_ARRAY_LONG, at("[1, 3, 1, 3, 1]") + 13u);
}
/* ---- M-11 duplicate key ---- */
static void M11_pos_same_name_in_different_objects(void)
{
    base(); /* "running_version" and "version" differ; "from"/"to" occur once each */
    CK(parse() == MF_OK);
}
static void M11_neg_duplicate_key(void)
{
    sub("{\"update_id\"", "{\"update_id\": \"dup\", \"update_id\"");
    ERR(MF_E_DUP_KEY, at(", \"update_id\"") + 2u);
}
/* ---- M-12 exact key sets ---- */
static void M12_pos_any_key_order(void)
{
    sub("{\"from\": \"1.4.0\", \"to\": \"1.5.0\"}", "{\"to\": \"1.5.0\", \"from\": \"1.4.0\"}");
    CK(parse() == MF_OK && strcmp(M.version_to, "1.5.0") == 0);
}
static void M12_neg_unknown_and_missing_key(void)
{
    sub("{\"update_id\"", "{\"zz_unknown\": 1, \"update_id\"");
    ERR(MF_E_UNKNOWN_KEY, 1u);
    sub(", \"to\": \"1.5.0\"}", "}");
    ERR(MF_E_MISSING_KEY, at("\"1.4.0\"},") + 7u);
}
/* ---- M-13 types ---- */
static void M13_pos_example_types(void)
{
    base();
    CK(parse() == MF_OK);
}
static void M13_neg_wrong_types(void)
{
    sub("\"telematics-agent\"", "5");
    ERR(MF_E_TYPE, at(" 5,") + 1u);
    sub("\"window_ms\": 1000", "\"window_ms\": \"1000\"");
    ERR(MF_E_TYPE, at("\"1000\""));
    sub("\"version\": {", "\"version\": [{");
    ERR(MF_E_TYPE, at("[{"));
    sub("\"vehicle_mode\": [\"PARKED\", \"DRIVE\"]", "\"vehicle_mode\": [2]");
    ERR(MF_E_TYPE, at("[2]") + 1u);
}
/* ---- M-14 ranges ---- */
static void M14_pos_boundaries(void)
{
    sub("\"priority_cap\": 60", "\"priority_cap\": 1");
    CK(parse() == MF_OK && M.priority_cap == 1u);
    sub("\"port\": 18080", "\"port\": 65535");
    CK(parse() == MF_OK && M.port == 65535u);
    sub("\"hold_down_s\": 10", "\"hold_down_s\": 0");
    CK(parse() == MF_OK && M.hold_down_s == 0u);
    sub("\"readiness_timeout_s\": 30", "\"readiness_timeout_s\": 1000000");
    CK(parse() == MF_OK && M.readiness_timeout_s == 1000000u);
}
static void M14_neg_out_of_range(void)
{
    sub("\"priority_cap\": 60", "\"priority_cap\": 61");
    ERR(MF_E_RANGE, at("61"));
    sub("\"priority_cap\": 60", "\"priority_cap\": 0");
    ERR(MF_E_RANGE, at("\"priority_cap\": 0") + 16u);
    sub("\"port\": 18080", "\"port\": 65536");
    ERR(MF_E_RANGE, at("65536"));
    sub("\"readiness_timeout_s\": 30", "\"readiness_timeout_s\": 0");
    ERR(MF_E_RANGE, at("\"readiness_timeout_s\": 0") + 23u);
    sub("\"window_ms\": 1000", "\"window_ms\": 1000000001");
    ERR(MF_E_RANGE, at("1000000001"));
}
/* ---- M-15 non-empty strings ---- */
static void M15_pos_one_character(void)
{
    sub("\"upd-1\"", "\"u\"");
    CK(parse() == MF_OK && strcmp(M.update_id, "u") == 0);
}
static void M15_neg_empty_string(void)
{
    sub("\"upd-1\"", "\"\"");
    ERR(MF_E_EMPTY_STR, at("\"\""));
}
/* ---- M-16 vehicle_mode and precondition_recheck ---- */
static void M16_pos_modes_and_stages(void)
{
    sub("[\"PARKED\", \"DRIVE\"]", "[\"DRIVE\"]");
    CK(parse() == MF_OK && M.mode_mask == 4u);
    sub("[\"START\", \"PROMOTE\"]", "[]");
    CK(parse() == MF_OK && M.recheck_mask == 0u);
    sub("[\"START\", \"PROMOTE\"]", "[\"PROMOTE\"]");
    CK(parse() == MF_OK && M.recheck_mask == 2u);
}
static void M16_neg_bad_modes_and_stages(void)
{
    sub("[\"PARKED\", \"DRIVE\"]", "[\"drive\"]");
    ERR(MF_E_MODE, at("\"drive\""));
    sub("[\"PARKED\", \"DRIVE\"]", "[\"PARKED\", \"PARKED\"]");
    ERR(MF_E_MODE, at(", \"PARKED\"]") + 2u);
    sub("[\"PARKED\", \"DRIVE\"]", "[]");
    ERR(MF_E_MODE, at("[]"));
    sub("[\"START\", \"PROMOTE\"]", "[\"STOP\"]");
    ERR(MF_E_RECHECK, at("\"STOP\""));
    sub("[\"START\", \"PROMOTE\"]", "[\"START\", \"START\"]");
    ERR(MF_E_RECHECK, at(", \"START\"]") + 2u);
}
/* ---- M-17 cpu_affinity ---- */
static void M17_pos_single_allowed_cpu(void)
{
    sub("[3]", "[1]");
    CK(parse() == MF_OK && M.cpu_affinity == 1u);
}
static void M17_neg_multi_empty_or_forbidden(void)
{
    sub("[3]", "[1, 3]");
    ERR(MF_E_CPU, at("[1, 3]"));
    sub("[3]", "[2]");
    ERR(MF_E_CPU, at("[2]"));
    sub("[3]", "[]");
    ERR(MF_E_CPU, at("[]"));
    sub("[3]", "[40]");
    ERR(MF_E_CPU, at("[40]"));
}
/* ---- M-18 run_as ---- */
static void M18_pos_non_root_10(void)
{
    base();
    CK(parse() == MF_OK && M.run_as_user == 10u && M.run_as_group == 10u);
}
static void M18_neg_root_or_other(void)
{
    sub("\"run_as_user\": 10", "\"run_as_user\": 0");
    ERR(MF_E_RUN_AS, at("\"run_as_user\": 0") + 15u);
    sub("\"run_as_group\": 10", "\"run_as_group\": 11");
    ERR(MF_E_RUN_AS, at("11"));
}
/* ---- M-19 package ---- */
static const char SHA[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
static void pkg(const char *file, const char *sha)
{
    char s[400];
    snprintf(s, sizeof s, "\"file\": \"%s\", \"sha256\": \"%s\"", file, sha);
    sub("\"file\": \"@PACKAGE_FILE@\", \"sha256\": \"@PACKAGE_SHA256@\"", s);
}
static void M19_pos_placeholders_or_filled(void)
{
    base();
    CK(parse() == MF_OK && strcmp(M.pkg_file, "@PACKAGE_FILE@") == 0);
    pkg("telematics-agent-150.tar", SHA);
    CK(parse() == MF_OK && strcmp(M.pkg_sha256, SHA) == 0);
}
static void M19_neg_mixed_or_malformed(void)
{
    size_t close;
    pkg("telematics-agent-150.tar", "@PACKAGE_SHA256@");
    close = at("\"local/ta:1.5.0\"}") + 16u;
    ERR(MF_E_PACKAGE, close);
    pkg("telematics-agent-150.tar", "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcde");
    CK(parse() == MF_E_PACKAGE);
    pkg("telematics-agent-150.tar", "0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef");
    CK(parse() == MF_E_PACKAGE);
    pkg("dir/telematics-agent-150.tar", SHA);
    CK(parse() == MF_E_PACKAGE);
    pkg("telematics-agent-150.tgz", SHA);
    CK(parse() == MF_E_PACKAGE);
}
/* ---- M-20 path ---- */
static void M20_pos_slash_path(void)
{
    sub("\"/health\"", "\"/\"");
    CK(parse() == MF_OK && strcmp(M.path, "/") == 0);
}
static void M20_neg_relative_path(void)
{
    sub("\"/health\"", "\"health\"");
    ERR(MF_E_PATH, at("\"health\""));
}
/* ---- M-21 migration release ---- */
static void M21_pos_migration_rules_met(void)
{
    base();
    rep("\"to\": \"1.5.0\"", "\"to\": \"2.0.0\"");
    rep("[\"PARKED\", \"DRIVE\"]", "[\"PARKED\"]");
    CK(parse() == MF_OK && M.mode_mask == 2u && strcmp(M.version_to, "2.0.0") == 0);
    sub("[\"PARKED\", \"DRIVE\"]", "[\"PARKED\"]"); /* PARKED-only is valid for any release */
    CK(parse() == MF_OK && M.mode_mask == 2u);
}
static void M21_neg_migration_rules_broken(void)
{
    sub("\"to\": \"1.5.0\"", "\"to\": \"2.0.0\""); /* still both modes */
    ERR(MF_E_MIGRATION, blen);
    base();
    rep("\"to\": \"1.5.0\"", "\"to\": \"2.0.0\"");
    rep("[\"PARKED\", \"DRIVE\"]", "[\"PARKED\"]");
    rep("\"from\": \"1.4.0\"", "\"from\": \"1.3.0\"");
    ERR(MF_E_MIGRATION, blen);
    base();
    rep("\"to\": \"1.5.0\"", "\"to\": \"2.0.0\"");
    rep("[\"PARKED\", \"DRIVE\"]", "[\"PARKED\"]");
    rep("\"running_version\": \"1.4.0\"", "\"running_version\": \"1.4.1\"");
    ERR(MF_E_MIGRATION, blen);
}
/* ---- M-22 conversion ---- */
static const mf_id_t IDS[] = {{"upd-1", 42u}, {"1.4.0", 140u}, {"1.5.0", 150u}};
static void M22_pos_conversion_to_core(void)
{
    core_manifest_t c;
    base();
    CK(parse() == MF_OK);
    CK(mf_to_core(&M, IDS, 3, &c) == MF_OK);
    CK(c.update_id == 42u && c.version_from == 140u && c.version_to == 150u && c.running_version == 140u);
    CK(c.allowed_modes == 6u && c.cpu_affinity == 3u && c.priority_cap == 60u && c.recheck == 3u);
    CK(c.window_ms == 1000u && c.precondition_timeout_s == 120u && c.hold_down_s == 10u);
    CK(c.rollback_window_s == 60u && c.evidence_timeout_s == 30u && c.watch_evidence_timeout_s == 5u);
    CK(c.probe_timeout_ms == 2000u && c.readiness_timeout_s == 30u);
}
static void M22_neg_unknown_id_refused(void)
{
    core_manifest_t c;
    const unsigned char *p = (const unsigned char *)&c;
    size_t i;
    int z = 1;
    base();
    CK(parse() == MF_OK);
    memset(&c, 0x5a, sizeof c);
    CK(mf_to_core(&M, IDS, 2, &c) == MF_E_ID); /* "1.5.0" missing */
    for (i = 0; i < sizeof c; i++)
        z &= p[i] == 0;
    CK(z);
    CK(mf_to_core(NULL, IDS, 3, &c) == MF_E_ARG && mf_to_core(&M, NULL, 3, &c) == MF_E_ARG);
}
/* ---- M-23 recheck ---- */
static void M23_pos_parsed_manifest_rechecks(void)
{
    base();
    CK(parse() == MF_OK && mf_recheck(&M, CPUS13) == MF_OK);
}
static void M23_neg_tampered_struct_refused(void)
{
    mf_manifest_t t;
    base();
    CK(parse() == MF_OK);
    t = M;
    t.priority_cap = 61u;
    CK(mf_recheck(&t, CPUS13) == MF_E_RANGE);
    t = M;
    t.cpu_affinity = 2u;
    CK(mf_recheck(&t, CPUS13) == MF_E_CPU);
    t = M;
    memset(t.service, 'a', sizeof t.service); /* not NUL-terminated */
    CK(mf_recheck(&t, CPUS13) == MF_E_STR_LONG);
    t = M;
    t.mode_mask = 1u;
    CK(mf_recheck(&t, CPUS13) == MF_E_MODE);
    CK(mf_recheck(NULL, CPUS13) == MF_E_ARG);
}
/* ---- Task 9 coverage (docs/COVERAGE_CLASSIFICATION.md) ---- */
/* M-5 / M-9 inside the cpu_affinity list: a leading zero, a fraction and a number above uint32 */
static void M9_neg_cpu_list_number_errors(void)
{
    sub("[3]", "[03]");
    ERR(MF_E_NUM, at("[03]") + 2);
    sub("[3]", "[3.0]");
    ERR(MF_E_NUM, at("[3.0]") + 2);
    sub("[3]", "[4294967296]");
    ERR(MF_E_NUM_RANGE, at("4294967296"));
}
/* M-22: a NULL output is refused */
static void M22_neg_null_output(void)
{
    base();
    CK(parse() == MF_OK);
    CK(mf_to_core(&M, IDS, 3, NULL) == MF_E_ARG);
}
/* M-23: every string rule and every relation rule (M-15, M-4, M-5, M-16, M-19 … M-21) is re-checked */
static void M23_neg_string_and_relation_rules_rechecked(void)
{
    mf_manifest_t t;
    base();
    CK(parse() == MF_OK);
    t = M;
    t.service[0] = '\0';
    CK(mf_recheck(&t, CPUS13) == MF_E_EMPTY_STR);
    t = M;
    t.service[1] = (char)0xC3;
    CK(mf_recheck(&t, CPUS13) == MF_E_NON_ASCII);
    t = M;
    t.service[1] = '\x01';
    CK(mf_recheck(&t, CPUS13) == MF_E_CTRL);
    t = M;
    t.service[1] = '\\';
    CK(mf_recheck(&t, CPUS13) == MF_E_ESCAPE);
    t = M;
    t.service[1] = '"';
    CK(mf_recheck(&t, CPUS13) == MF_E_SYNTAX);
    t = M;
    t.path[0] = 'h';
    CK(mf_recheck(&t, CPUS13) == MF_E_PATH);
    t = M;
    t.recheck_mask = 4u;
    CK(mf_recheck(&t, CPUS13) == MF_E_RECHECK);
    t = M;
    strcpy(t.pkg_file, "x.tar"); /* a filled file with the sha256 placeholder */
    CK(mf_recheck(&t, CPUS13) == MF_E_PACKAGE);
    t = M;
    strcpy(t.version_to, "2.0.0"); /* a migration release with both vehicle modes */
    CK(mf_recheck(&t, CPUS13) == MF_E_MIGRATION);
}
static void names_and_classes(void)
{
    CK(strcmp(mf_err_name(MF_OK), "MF_OK") == 0 && strcmp(mf_err_class(MF_OK), "accept") == 0);
    CK(strcmp(mf_err_name(MF_E_DUP_KEY), "MF_E_DUP_KEY") == 0 && strcmp(mf_err_class(MF_E_DUP_KEY), "KEY") == 0);
    CK(strcmp(mf_err_class(MF_E_NON_ASCII), "ENCODING") == 0 && strcmp(mf_err_class(MF_E_DEPTH), "TYPE") == 0);
    CK(strcmp(mf_err_name(MF_E_COUNT), "?") == 0 && strcmp(mf_err_class(-1), "?") == 0);
}

static const th_case_t cases[] = {
    {"M1_pos_parse_fills_output", M1_pos_parse_fills_output},
    {"M1_neg_error_zeroes_output_and_null_args", M1_neg_error_zeroes_output_and_null_args},
    {"M2_pos_allowed_mask_from_caller", M2_pos_allowed_mask_from_caller},
    {"M2_neg_cpu_outside_caller_mask", M2_neg_cpu_outside_caller_mask},
    {"M3_pos_exactly_max_size", M3_pos_exactly_max_size},
    {"M3_neg_empty_and_too_long", M3_neg_empty_and_too_long},
    {"M4_pos_tab_cr_lf_whitespace", M4_pos_tab_cr_lf_whitespace},
    {"M4_neg_non_ascii_and_control", M4_neg_non_ascii_and_control},
    {"M5_pos_subset_accepted", M5_pos_subset_accepted},
    {"M5_neg_literals_numbers_escapes_syntax", M5_neg_literals_numbers_escapes_syntax},
    {"M6_pos_surrounding_whitespace", M6_pos_surrounding_whitespace},
    {"M6_neg_trailing_and_non_object", M6_neg_trailing_and_non_object},
    {"M7_pos_depth_three", M7_pos_depth_three},
    {"M7_neg_depth_four", M7_neg_depth_four},
    {"M8_pos_127_bytes", M8_pos_127_bytes},
    {"M8_neg_128_bytes", M8_neg_128_bytes},
    {"M9_pos_largest_uint_reaches_field_rule", M9_pos_largest_uint_reaches_field_rule},
    {"M9_neg_above_uint32", M9_neg_above_uint32},
    {"M10_pos_four_elements_reach_field_rule", M10_pos_four_elements_reach_field_rule},
    {"M10_neg_five_elements", M10_neg_five_elements},
    {"M11_pos_same_name_in_different_objects", M11_pos_same_name_in_different_objects},
    {"M11_neg_duplicate_key", M11_neg_duplicate_key},
    {"M12_pos_any_key_order", M12_pos_any_key_order},
    {"M12_neg_unknown_and_missing_key", M12_neg_unknown_and_missing_key},
    {"M13_pos_example_types", M13_pos_example_types},
    {"M13_neg_wrong_types", M13_neg_wrong_types},
    {"M14_pos_boundaries", M14_pos_boundaries},
    {"M14_neg_out_of_range", M14_neg_out_of_range},
    {"M15_pos_one_character", M15_pos_one_character},
    {"M15_neg_empty_string", M15_neg_empty_string},
    {"M16_pos_modes_and_stages", M16_pos_modes_and_stages},
    {"M16_neg_bad_modes_and_stages", M16_neg_bad_modes_and_stages},
    {"M17_pos_single_allowed_cpu", M17_pos_single_allowed_cpu},
    {"M17_neg_multi_empty_or_forbidden", M17_neg_multi_empty_or_forbidden},
    {"M18_pos_non_root_10", M18_pos_non_root_10},
    {"M18_neg_root_or_other", M18_neg_root_or_other},
    {"M19_pos_placeholders_or_filled", M19_pos_placeholders_or_filled},
    {"M19_neg_mixed_or_malformed", M19_neg_mixed_or_malformed},
    {"M20_pos_slash_path", M20_pos_slash_path},
    {"M20_neg_relative_path", M20_neg_relative_path},
    {"M21_pos_migration_rules_met", M21_pos_migration_rules_met},
    {"M21_neg_migration_rules_broken", M21_neg_migration_rules_broken},
    {"M22_pos_conversion_to_core", M22_pos_conversion_to_core},
    {"M22_neg_unknown_id_refused", M22_neg_unknown_id_refused},
    {"M23_pos_parsed_manifest_rechecks", M23_pos_parsed_manifest_rechecks},
    {"M23_neg_tampered_struct_refused", M23_neg_tampered_struct_refused},
    {"M9_neg_cpu_list_number_errors", M9_neg_cpu_list_number_errors},
    {"M22_neg_null_output", M22_neg_null_output},
    {"M23_neg_string_and_relation_rules_rechecked", M23_neg_string_and_relation_rules_rechecked},
    {"names_and_classes", names_and_classes},
};

int main(void) { return th_run("test_manifest", cases, sizeof cases / sizeof cases[0]); }
