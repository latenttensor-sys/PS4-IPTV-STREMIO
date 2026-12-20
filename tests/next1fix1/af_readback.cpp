// NEXT1-FIX1 (F6, audio-regress-off): what the console's mpv 0.34.1 gives back for "af" after V7 set its chain.
// The Validation compared that string with V7's own; this shows whether mpv returns it unchanged.
//   af_readback "<af value>"
#include <cstdio>
#include <cstring>
#include "libmpv/client.h"

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    mpv_handle *h = mpv_create();
    mpv_set_option_string(h, "ao", "null");
    mpv_set_option_string(h, "vo", "null");
    if (mpv_initialize(h) < 0) return 3;
    const int rc = mpv_set_property_string(h, "af", argv[1]);
    char *back = mpv_get_property_string(h, "af");
    printf("set rc=%d\nset : %s\nback: %s\nequal: %s\n", rc, argv[1], back ? back : "(null)",
           back && strcmp(back, argv[1]) == 0 ? "yes" : "NO");
    mpv_free(back);
    mpv_terminate_destroy(h);
    return 0;
}
