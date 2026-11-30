#include "term_profile.h"

#include <stdio.h>
#include <string.h>

static const term_profile_t s_profiles[] = {
    {
        .id = TERM_PROFILE_VT100,
        .name = "VT100",
        .short_name = "VT100",
        .term = "vt100",
        .cols = 80,
        .rows = 24,
        .native = false,
        .has_reverse = true,
        .has_el = true,
        .has_ed = true,
        .avoid_last_col = false,
    },
    {
        .id = TERM_PROFILE_TV910,
        .name = "TeleVideo 910",
        .short_name = "TV910",
        .term = "tvi910",
        .cols = 80,
        .rows = 24,
        .native = true,
        .has_reverse = false, /* the Freedom 100 leaks ESC G's trailing byte */
        .has_el = true,
        .has_ed = true,
        .avoid_last_col = true,
    },
};

static const term_profile_t *s_active = &s_profiles[TERM_PROFILE_VT100];

const term_profile_t *term_profile_get(term_profile_id_t id)
{
    if (id < 0 || id >= (term_profile_id_t)(sizeof(s_profiles) / sizeof(s_profiles[0]))) {
        return &s_profiles[TERM_PROFILE_VT100];
    }
    return &s_profiles[id];
}

const term_profile_t *term_profile_active(void)
{
    return s_active;
}

void term_profile_set_active(const term_profile_t *profile)
{
    s_active = profile != NULL ? profile : &s_profiles[TERM_PROFILE_VT100];
}

term_profile_id_t term_profile_from_level(bool high)
{
    return high ? TERM_PROFILE_TV910 : TERM_PROFILE_VT100;
}

term_key_t term_profile_key_special(const term_profile_t *profile, uint8_t ch)
{
    if (profile == NULL) {
        profile = &s_profiles[TERM_PROFILE_VT100];
    }

    if (profile->native) {
        switch (ch) {
        case 0x0B: /* ^K */
            return TERM_KEY_UP;
        case 0x0A: /* ^J, and ^V on this Freedom 100 */
        case 0x16:
            return TERM_KEY_DOWN;
        case 0x0C: /* ^L */
            return TERM_KEY_RIGHT;
        case 0x08: /* ^H: the left arrow (and the BS key share this code) */
            return TERM_KEY_LEFT;
        case 0x7F: /* RUB OUT is the usable backspace on this keyboard */
            return TERM_KEY_BACKSPACE;
        case 0x0D: /* CR */
            return TERM_KEY_ENTER;
        case 0x12: /* ^R: repaint (^L is the right arrow) */
            return TERM_KEY_REDRAW;
        default:
            return TERM_KEY_NONE;
        }
    }

    switch (ch) {
    case 0x0D:
    case 0x0A:
        return TERM_KEY_ENTER;
    case 0x08:
    case 0x7F:
        return TERM_KEY_BACKSPACE;
    case 0x0C: /* ^L */
        return TERM_KEY_REDRAW;
    default:
        return TERM_KEY_NONE;
    }
}

/* -------------------------------------------------------------------------- */
/* Sequence emitters                                                          */
/* -------------------------------------------------------------------------- */

static size_t copy_seq(char *out, size_t cap, const char *seq, size_t len)
{
    if (out == NULL || cap < len) {
        return 0;
    }
    memcpy(out, seq, len);
    return len;
}

size_t term_profile_clear(const term_profile_t *profile, char *out, size_t cap)
{
    if (profile == NULL) {
        profile = &s_profiles[TERM_PROFILE_VT100];
    }

    size_t pos = 0;
    if (profile->native) {
        /* ^Z clears the screen; some TVI910 units do not home, so follow it
         * with an explicit cursor address and reset the video attribute. */
        size_t n = copy_seq(out + pos, cap - pos, "\x1a", 1);
        if (n == 0) {
            return 0;
        }
        pos += n;
        n = term_profile_cup(profile, out + pos, cap - pos, 0, 0);
        if (n == 0) {
            return 0;
        }
        pos += n;
        if (profile->has_reverse) {
            n = copy_seq(out + pos, cap - pos, "\x1bG0", 3);
            if (n == 0) {
                return 0;
            }
            pos += n;
        }
        return pos;
    }

    size_t n = copy_seq(out, cap, "\x1b[2J\x1b[H", 7);
    return n;
}

size_t term_profile_home(const term_profile_t *profile, char *out, size_t cap)
{
    if (profile == NULL) {
        profile = &s_profiles[TERM_PROFILE_VT100];
    }
    if (profile->native) {
        return term_profile_cup(profile, out, cap, 0, 0);
    }
    return copy_seq(out, cap, "\x1b[H", 3);
}

size_t term_profile_cup(const term_profile_t *profile, char *out, size_t cap,
                        int row, int col)
{
    if (profile == NULL) {
        profile = &s_profiles[TERM_PROFILE_VT100];
    }

    if (row < 0) {
        row = 0;
    }
    if (col < 0) {
        col = 0;
    }
    if (row >= (int)profile->rows) {
        row = (int)profile->rows - 1;
    }
    if (col >= (int)profile->cols) {
        col = (int)profile->cols - 1;
    }

    if (profile->native) {
        if (out == NULL || cap < 4) {
            return 0;
        }
        out[0] = 0x1B;
        out[1] = '=';
        out[2] = (char)(row + 32);
        out[3] = (char)(col + 32);
        return 4;
    }

    int n = snprintf(out, cap, "\x1b[%d;%dH", row + 1, col + 1);
    if (n < 0 || (size_t)n >= cap) {
        return 0;
    }
    return (size_t)n;
}

size_t term_profile_el(const term_profile_t *profile, char *out, size_t cap)
{
    if (profile == NULL) {
        profile = &s_profiles[TERM_PROFILE_VT100];
    }
    if (!profile->has_el) {
        return 0;
    }
    if (profile->native) {
        return copy_seq(out, cap, "\x1bT", 2);
    }
    return copy_seq(out, cap, "\x1b[K", 3);
}

size_t term_profile_ed(const term_profile_t *profile, char *out, size_t cap)
{
    if (profile == NULL) {
        profile = &s_profiles[TERM_PROFILE_VT100];
    }
    if (!profile->has_ed) {
        return 0;
    }
    if (profile->native) {
        return copy_seq(out, cap, "\x1bY", 2);
    }
    return copy_seq(out, cap, "\x1b[J", 3);
}

size_t term_profile_reverse(const term_profile_t *profile, char *out, size_t cap,
                            bool on)
{
    if (profile == NULL) {
        profile = &s_profiles[TERM_PROFILE_VT100];
    }
    if (!profile->has_reverse) {
        return 0;
    }
    if (profile->native) {
        return copy_seq(out, cap, on ? "\x1bG4" : "\x1bG0", 3);
    }
    return copy_seq(out, cap, on ? "\x1b[7m" : "\x1b[27m", on ? 4 : 5);
}
