# Ooura FFT

Vendored from the author's official [1D/2D FFT package](https://www.kurims.kyoto-u.ac.jp/~ooura/fft.html), `fft.tgz`, updated 2006-12-28.

- Included files: `fftsg.c` and the package `readme.txt`. The original vslib.dll uses the fftsg variant
  (`cftfsub(n, a, ip, nw, w)` call shape, `makeipt` bit-reversal table).
- Archive SHA-256: `52BB637C70B971958EC79C9C8752B1DF5FF0218A4DB4510E60826E0CB79B5296`.
- `fftsg.c` upstream SHA-256: `21F8EA961F13284B0272798AF99C5AD6081CD30F339C5D4BCF82C05B19FBDC2A`.
- Local change: after `#include <math.h>` in the makewt/makect block, `cos`/`sin` are redirected
  to `vslib_crt_cos`/`vslib_crt_sin` (bit-exact MSVC CRT reimplementation) so the twiddle tables
  match the original DLL bit for bit.

Copyright Takuya Ooura, 1996-2001. The author permits use, copying, modification,
and distribution without fee; refer to the package when modifying the code.
Used by the built-in synthesizer port (spectral correction 0x100274c0 / 0x10028740).
