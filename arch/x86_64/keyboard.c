/* The keyboard sends a number ("scancode") when a key goes down, and the same
 * number + 128 when it comes up. We turn those into characters. */
#include "x86.h"

static const char plain[128] =
    "\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char shifted[128] =
    "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";

static bool shift, ctrl, caps, extended;

void keyboard_irq(void) {
    u8 code = inb(0x60);
    if (code == 0xE0) { extended = true; return; }
    bool ext = extended, down = !(code & 0x80);
    extended = false;
    code &= 0x7F;
    if (code == 0x1D) { ctrl = down; return; }
    if (!ext && (code == 0x2A || code == 0x36)) { shift = down; return; }
    if (!down) return;
    if (code == 0x3A) { caps = !caps; return; }
    if (ext) switch (code) {
        case 0x48: key_push(KEY_UP); return;
        case 0x50: key_push(KEY_DOWN); return;
        case 0x4B: key_push(KEY_LEFT); return;
        case 0x4D: key_push(KEY_RIGHT); return;
        case 0x47: key_push(KEY_HOME); return;
        case 0x4F: key_push(KEY_END); return;
        case 0x53: key_push(KEY_DELETE); return;
        case 0x1C: key_push('\n'); return;
        case 0x35: key_push('/'); return;
        default: return;
    }
    char c = shift ? shifted[code] : plain[code];
    if (caps && c >= 'a' && c <= 'z') c -= 32;
    else if (caps && c >= 'A' && c <= 'Z') c += 32;
    if (ctrl) c = CTRL(c);
    if (c) key_push(c);
}
