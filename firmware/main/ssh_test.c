/*
 * Unit tests for the SSH helpers (fingerprints, base64, TOFU policy, error text).
 *
 *     cc -o test_ssh main/ssh_util.c main/ssh_test.c -I main
 */

#include "ssh_util.h"

#include <stdio.h>
#include <string.h>

static int s_checks;
static int s_failures;

static void check(bool condition, const char *name)
{
    s_checks++;
    if (!condition) {
        s_failures++;
        printf("  FAIL %s\n", name);
    }
}

static void begin_group(const char *name)
{
    printf("[ssh-test] %s\n", name);
}

static void end_group(const char *id, int failures_before)
{
    printf("[ssh-test] %s: %s\n", id,
           (s_failures - failures_before) == 0 ? "PASS" : "FAIL");
}

static void test_base64(void)
{
    int before = s_failures;
    begin_group("P6 fingerprint encoding: base64");

    char out[64];

    check(ssh_base64_encode((const uint8_t *)"", 0, out, sizeof(out)) == 0 &&
              out[0] == '\0',
          "empty input");
    check(ssh_base64_encode((const uint8_t *)"f", 1, out, sizeof(out)) == 4 &&
              strcmp(out, "Zg==") == 0,
          "single byte padded once");
    check(ssh_base64_encode((const uint8_t *)"fo", 2, out, sizeof(out)) == 4 &&
              strcmp(out, "Zm8=") == 0,
          "two bytes padded twice");
    check(ssh_base64_encode((const uint8_t *)"foo", 3, out, sizeof(out)) == 4 &&
              strcmp(out, "Zm9v") == 0,
          "three bytes, no padding");
    check(ssh_base64_encode((const uint8_t *)"foobar", 6, out, sizeof(out)) == 8 &&
              strcmp(out, "Zm9vYmFy") == 0,
          "six bytes");
    check(ssh_base64_encode((const uint8_t *)"foo", 3, out, 4) == 0,
          "small buffer is rejected");

    end_group("P6-base64", before);
}

static void test_fingerprint(void)
{
    int before = s_failures;
    begin_group("P6-T03 SHA256 fingerprint formatting");

    uint8_t hash[32];
    memset(hash, 0, sizeof(hash));
    char out[128];

    check(ssh_fingerprint_format(hash, sizeof(hash), out, sizeof(out)),
          "format succeeds");
    check(strncmp(out, "SHA256:", 7) == 0, "prefix is SHA256:");
    check(strlen(out) == 7 + 44, "32 bytes encode to 44 characters");
    check(out[strlen(out) - 1] == '=', "padding present");

    /* A real-world style hash: first byte 0x01, rest 0xFF. */
    memset(hash, 0xFF, sizeof(hash));
    hash[0] = 0x01;
    check(ssh_fingerprint_format(hash, sizeof(hash), out, sizeof(out)),
          "arbitrary hash formats");
    check(strcmp(out, "SHA256:Af////////////////////////////////////////8=") == 0,
          "known vector");

    check(!ssh_fingerprint_format(hash, sizeof(hash), out, 8),
          "tiny buffer is rejected");

    end_group("P6-T03", before);
}

static void test_hostkey_policy(void)
{
    int before = s_failures;
    begin_group("P6-T03/T04 TOFU policy");

    const char *fp_a = "SHA256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const char *fp_b = "SHA256:BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB=";

    check(ssh_hostkey_check(2, "", fp_a) == SSH_HOSTKEY_IGNORE,
          "policy off ignores everything");
    check(ssh_hostkey_check(2, fp_a, fp_b) == SSH_HOSTKEY_IGNORE,
          "policy off ignores a mismatch");

    check(ssh_hostkey_check(1, "", fp_a) == SSH_HOSTKEY_ACCEPT_NEW,
          "TOFU stores the first key");
    check(ssh_hostkey_check(1, fp_a, fp_a) == SSH_HOSTKEY_ACCEPT_MATCH,
          "TOFU accepts the same key");
    check(ssh_hostkey_check(1, fp_a, fp_b) == SSH_HOSTKEY_REJECT_MISMATCH,
          "TOFU blocks a changed key");

    check(ssh_hostkey_check(0, "", fp_a) == SSH_HOSTKEY_REJECT_UNKNOWN,
          "strict refuses an unknown key");
    check(ssh_hostkey_check(0, fp_a, fp_a) == SSH_HOSTKEY_ACCEPT_MATCH,
          "strict accepts a known key");
    check(ssh_hostkey_check(0, fp_a, fp_b) == SSH_HOSTKEY_REJECT_MISMATCH,
          "strict blocks a changed key");

    check(ssh_hostkey_check(1, fp_a, "") == SSH_HOSTKEY_REJECT_UNKNOWN,
          "empty presented key is refused");

    end_group("P6-T03/T04", before);
}

static void test_error_text(void)
{
    int before = s_failures;
    begin_group("P6-T06/T08/T09 error messages");

    check(strstr(ssh_err_text(SSH_ERR_DNS), "resolve") != NULL,
          "DNS error mentions resolution");
    check(strstr(ssh_err_text(SSH_ERR_TIMEOUT), "timed out") != NULL,
          "timeout is explicit");
    check(strstr(ssh_err_text(SSH_ERR_AUTH), "authentication") != NULL,
          "auth error mentions authentication");
    check(strstr(ssh_err_text(SSH_ERR_HOST_KEY_MISMATCH), "blocked") != NULL,
          "key mismatch says the connection is blocked");
    check(ssh_err_text(SSH_OK)[0] != '\0', "success has text");

    end_group("P6-errors", before);
}

int ssh_test_run(void)
{
    s_checks = 0;
    s_failures = 0;

    printf("[ssh-test] starting\n");

    test_base64();
    test_fingerprint();
    test_hostkey_policy();
    test_error_text();

    printf("[ssh-test] %d checks, %d failure(s): %s\n", s_checks, s_failures,
           s_failures == 0 ? "ALL PASS" : "FAILED");
    return s_failures;
}