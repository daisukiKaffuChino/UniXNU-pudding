#!/usr/bin/env python3
"""Install the real framebuffer mark and persistent log-ring providers."""
import argparse
from pathlib import Path

MARKER = "/* PUDDING_FBCON_LOG_RING: persistent framebuffer diagnostic capture. */"
ANCHOR = "static unsigned int\npudding_fbcon_receive_ready(void)"
BLOCK = r"""
/* PUDDING_FBCON_LOG_RING: persistent framebuffer diagnostic capture. */
#define PUDDING_LOG_RING_BYTES (1024 * 1024)

static char pudding_log_ring[PUDDING_LOG_RING_BYTES];
static uint64_t pudding_log_total;

static void
pudding_log_append(const char *s)
{
    uint64_t total = pudding_log_total;
    uint64_t pos = total % PUDDING_LOG_RING_BYTES;

    for (; *s != '\0'; s++) {
        pudding_log_ring[pos] = *s;
        pos++;
        if (pos == PUDDING_LOG_RING_BYTES) {
            pos = 0;
        }
        total++;
    }
    pudding_log_total = total;
}

uint64_t
pudding_log_bytes(void)
{
    return pudding_log_total;
}

uint32_t
pudding_log_ring_size(void)
{
    return PUDDING_LOG_RING_BYTES;
}

void
pudding_log_copy(uint64_t offset, void *dst, size_t len)
{
    char *out = (char *)dst;
    uint64_t pos = offset % PUDDING_LOG_RING_BYTES;

    for (size_t i = 0; i < len; i++) {
        out[i] = pudding_log_ring[pos];
        pos++;
        if (pos == PUDDING_LOG_RING_BYTES) {
            pos = 0;
        }
    }
}

void pudding_fbcon_mark(const char *s);
void
pudding_fbcon_mark(const char *s)
{
    if (s == NULL) {
        return;
    }
    pudding_log_append(s);
    if (pudding_fbcon_base == NULL) {
        return;
    }
    for (; *s != '\0'; s++) {
        pudding_fbcon_transmit_data((uint8_t)*s);
    }
}
"""


def install(xnu_work: Path) -> None:
    path = xnu_work / "pexpert/arm/pe_serial.c"
    text = path.read_text(encoding="utf-8")
    if MARKER in text:
        required = (
            "pudding_log_append(const char *s)",
            "pudding_log_bytes(void)",
            "pudding_log_ring_size(void)",
            "pudding_log_copy(uint64_t offset, void *dst, size_t len)",
            "pudding_fbcon_mark(const char *s)",
        )
        if not all(item in text for item in required):
            raise SystemExit("partial Pudding log-ring installation; refusing to rewrite")
        print(f"already installed: {path}")
        return
    if text.count(ANCHOR) != 1 or text.count("pudding_fbcon_transmit_data(uint8_t c)") != 1:
        raise SystemExit("Pudding framebuffer console anchors missing or ambiguous")
    if "pudding_fbcon_base" not in text:
        raise SystemExit("Pudding framebuffer console state is missing")
    text = text.replace(ANCHOR, BLOCK + "\n" + ANCHOR, 1)
    path.write_text(text, encoding="utf-8", newline="\n")
    print(f"installed framebuffer mark and log-ring providers: {path}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xnu-work", type=Path, required=True)
    args = parser.parse_args()
    install(args.xnu_work.resolve())


if __name__ == "__main__":
    main()
