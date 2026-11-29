/* MiniCC M14c - x87 Mandelbrot iteration-count checksum.
 *
 * 100% original MIT code.  A bounded exact-threshold escape-time grid; the
 * checksum is built only from integer iteration counts and integer row sums.
 */
#include "rw_common.h"

#define MB_W 120
#define MB_H 60
#define MB_MAX 80

static unsigned char g_count[MB_H][MB_W];
static int g_hist[MB_MAX + 1];

int main(void)
{
    int x, y, i;
    unsigned int sum = 0;
    unsigned int chk = 2166136261u;
    double cr, ci;

    rw_out("__MINICC_BEGIN__\n");
    for (x = 0; x <= MB_MAX; x++)
        g_hist[x] = 0;
    for (y = 0; y < MB_H; y++) {
        ci = -1.25 + 2.50 * (double)y / (double)(MB_H - 1);
        for (x = 0; x < MB_W; x++) {
            double zr = 0.0;
            double zi = 0.0;
            int it = 0;
            cr = -2.20 + 3.20 * (double)x / (double)(MB_W - 1);
            while (it < MB_MAX) {
                double zr2 = zr * zr;
                double zi2 = zi * zi;
                if (zr2 + zi2 > 4.0)
                    break;
                zi = 2.0 * zr * zi + ci;
                zr = zr2 - zi2 + cr;
                it++;
            }
            g_count[y][x] = (unsigned char)it;
            g_hist[it]++;
            sum += (unsigned int)it;
            chk ^= (unsigned int)it;
            chk *= 16777619u;
        }
    }
    rw_out("MANDEL|w=%d|h=%d|max=%d|sum=%u|chk=%08x\n",
           MB_W, MB_H, MB_MAX, sum, (unsigned int)chk);
    for (i = 0; i <= MB_MAX; i++) {
        if (g_hist[i] != 0)
            rw_out("MANDEL|H|%d|%d\n", i, g_hist[i]);
    }
    for (y = 0; y < MB_H; y++) {
        unsigned int row = 2166136261u;
        for (x = 0; x < MB_W; x++) {
            row ^= g_count[y][x];
            row *= 16777619u;
        }
        rw_out("MANDEL|R|%d|%08x\n", y, (unsigned int)row);
    }
    rw_out("__MINICC_END__\n");
    return 0;
}
