#include "ssh_util.h"

#include <string.h>

const char *ssh_err_text(ssh_err_t err)
{
    switch (err) {
    case SSH_OK:                    return "ok";
    case SSH_ERR_NOT_CONFIGURED:    return "SSH host or user is not configured";
    case SSH_ERR_DNS:               return "cannot resolve the host name";
    case SSH_ERR_TCP:               return "cannot open the TCP connection";
    case SSH_ERR_TIMEOUT:           return "connection timed out";
    case SSH_ERR_HANDSHAKE:         return "SSH handshake failed (algorithm mismatch?)";
    case SSH_ERR_HOST_KEY_NEW:      return "host key not trusted (strict policy)";
    case SSH_ERR_HOST_KEY_MISMATCH: return "host key changed, connection blocked";
    case SSH_ERR_AUTH:              return "authentication failed (check user and password)";
    case SSH_ERR_AUTH_METHOD:       return "no supported authentication method";
    case SSH_ERR_SESSION:           return "SSH session error";
    case SSH_ERR_CHANNEL:           return "cannot open the SSH channel";
    case SSH_ERR_MEMORY:            return "out of memory";
    case SSH_ERR_IO:                return "I/O error on the SSH channel";
    default:                        return "unknown SSH error";
    }
}

size_t ssh_base64_encode(const uint8_t *data, size_t len, char *out,
                         size_t out_size)
{
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    size_t need = ((len + 2) / 3) * 4;
    if (out_size < need + 1) {
        return 0;
    }

    size_t pos = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t chunk = (uint32_t)data[i] << 16;
        int remaining = (int)(len - i);

        if (remaining > 1) {
            chunk |= (uint32_t)data[i + 1] << 8;
        }
        if (remaining > 2) {
            chunk |= data[i + 2];
        }

        out[pos++] = alphabet[(chunk >> 18) & 0x3F];
        out[pos++] = alphabet[(chunk >> 12) & 0x3F];
        out[pos++] = remaining > 1 ? alphabet[(chunk >> 6) & 0x3F] : '=';
        out[pos++] = remaining > 2 ? alphabet[chunk & 0x3F] : '=';
    }

    out[pos] = '\0';
    return pos;
}

bool ssh_fingerprint_format(const uint8_t *hash, size_t hash_len, char *out,
                            size_t out_size)
{
    if (out == NULL || out_size < 8) {
        return false;
    }

    const char *prefix = "SHA256:";
    size_t prefix_len = strlen(prefix);
    if (out_size <= prefix_len) {
        return false;
    }
    memcpy(out, prefix, prefix_len);

    size_t written = ssh_base64_encode(hash, hash_len, out + prefix_len,
                                       out_size - prefix_len);
    return written > 0;
}

ssh_hostkey_decision_t ssh_hostkey_check(int policy, const char *stored,
                                         const char *presented)
{
    if (policy == 2) { /* off */
        return SSH_HOSTKEY_IGNORE;
    }
    if (presented == NULL || presented[0] == '\0') {
        return SSH_HOSTKEY_REJECT_UNKNOWN;
    }
    if (stored == NULL || stored[0] == '\0') {
        return policy == 0 ? SSH_HOSTKEY_REJECT_UNKNOWN : SSH_HOSTKEY_ACCEPT_NEW;
    }
    if (strcmp(stored, presented) == 0) {
        return SSH_HOSTKEY_ACCEPT_MATCH;
    }
    return SSH_HOSTKEY_REJECT_MISMATCH;
}