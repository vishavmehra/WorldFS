/* tests/py/seal_shim.c -- host helper for the audit tests in tests/py: reads audit lines on stdin,
 * seals each with the real audit_chain.c and writes them on stdout. With one argument, that file's
 * bytes are the key (a keyed chain); without, a plain hash chain. Not part of the QNX build. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/audit_chain.h"

int main(int argc, char **argv) {
    audit_chain_t c;
    uint8_t key[256];
    size_t klen = 0;
    char line[512], out[1024];
    if (argc > 1) {
        FILE *k = fopen(argv[1], "rb");
        if (k == NULL) {
            return 2;
        }
        klen = fread(key, 1, sizeof key, k);
        fclose(k);
    }
    audit_chain_init(&c, klen > 0 ? key : NULL, klen);
    while (fgets(line, sizeof line, stdin) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (audit_chain_seal(&c, line, out, sizeof out) < 0) {
            return 1;
        }
        puts(out);
    }
    return 0;
}
