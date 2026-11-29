/* =============================================================================
 *  MiniOS 2.0 - UMPZ transparent raw-deflate container (M12a)
 *
 *  100% original MIT-licensed implementation.  No third-party inflate code.
 *
 *  Container layout (all integers little-endian):
 *
 *      bytes  0..3   magic "UMPZ"
 *      bytes  4..7   orig_size  exact uncompressed byte length
 *      bytes  8..11  comp_size  raw RFC 1951 deflate payload length
 *      bytes 12..15  adler32    RFC 1950 Adler-32 over the uncompressed data
 *      bytes 16..    raw RFC 1951 deflate stream
 *
 *  The kernel calls umpz_maybe_inflate() after every disk/RAMFS read.  Files
 *  without the UMPZ magic pass through untouched, so the same load path keeps
 *  serving plain executables and transparently expands compressed ones.
 * ============================================================================= */
#ifndef UMPZ_H
#define UMPZ_H

/* Inflate `dst` in place when it starts with a valid UMPZ header.
 *
 *   dst     - buffer that currently holds the file bytes
 *   max     - capacity of `dst` in bytes
 *   io_size - in: bytes currently in `dst`; out: uncompressed length
 *
 * Returns 1 when the buffer now holds the uncompressed image (including the
 * plain passthrough case), or 0 when the header/stream/checksum is corrupt.
 * A successful call never writes outside dst[0 .. max). */
int umpz_maybe_inflate(unsigned char *dst, unsigned int max,
                       unsigned int *io_size);

/* M15: same contract as umpz_maybe_inflate(), but the compressed payload may
 * be staged in `scratch` when it cannot stay inside `dst`.
 *
 * The in-place path needs `orig_size + comp_size <= max`.  A 944 KiB code
 * window cannot satisfy that for a ~900 KB image compressed to ~220 KB, so
 * when `scratch` is non-NULL and `comp_size <= scratch_max` the payload is
 * copied there first and inflated into dst[0 .. orig_size) instead.
 *
 *   scratch     - optional staging buffer (may be NULL to disable)
 *   scratch_max - capacity of `scratch` in bytes
 *
 * Note that umpz_maybe_inflate() is exactly
 * umpz_maybe_inflate_scratch(dst, max, NULL, 0, io_size). */
int umpz_maybe_inflate_scratch(unsigned char *dst, unsigned int max,
                               unsigned char *scratch, unsigned int scratch_max,
                               unsigned int *io_size);

#endif /* UMPZ_H */
