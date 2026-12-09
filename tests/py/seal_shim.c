/* tests/py/seal_shim.c -- host helper for tests/py/test_audit_report_sealed.py: reads audit lines
 * on stdin, seals each with the real audit_chain.c and writes them on stdout. Not part of the QNX
 * build. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/audit_chain.h"

int main(void) {
    audit_chain_t c;
    char line[512], out[1024];
    audit_chain_init(&c, NULL, 0);
    while (fgets(line, sizeof line, stdin) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (audit_chain_seal(&c, line, out, sizeof out) < 0) {
            return 1;
        }
        puts(out);
    }
    return 0;
}
