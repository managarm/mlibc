#include <assert.h>
#include <string.h>

int main() {
        unsigned char buf[32];
        memset(buf, 0xff, sizeof(buf));

        explicit_bzero(buf + 4, 16);
        for (size_t i = 0; i < sizeof(buf); i++)
                assert(buf[i] == ((i >= 4 && i < 20) ? 0 : 0xff));

        /* A zero length changes nothing. */
        explicit_bzero(buf, 0);
        assert(buf[0] == 0xff);

        return 0;
}
