# A trained network (train.cpp's net.bin, 32-bit numbers) as the page loads it (16-bit): pack.py <in> <out>
import sys, numpy as np
b = open(sys.argv[1], 'rb').read(); h = np.frombuffer(b, '<i4', 6); w = np.frombuffer(b, '<f4', offset=24).copy()
assert h[0] == 0x32473243
k = (h[1] + 1) * h[2]; e = k + h[2] * h[3]; n = e + h[3] + (h[3] + 1) * h[4] + (h[4] + 1) * h[5]; w[n:] = 0   # (the rest is only there to fill up)
# the page keeps the first two layers in 16 bits (net.h netShort): the first's numbers must stay under 16, the second's
# under 1. A unit whose second-layer numbers are larger gets its first-layer ones multiplied and these divided by the same:
# max(0, s x) = s max(0, x), so it is still the same network
A = w[:k].reshape(-1, h[2]); B = w[k:e].reshape(h[2], h[3]); s = np.maximum(1, abs(B).max(1) / 0.98); A *= s; B /= s[:, None]
assert np.isfinite(w).all() and abs(w).max() < 60000 and abs(A).max() < 16 and abs(B).max() < 1
o = np.array([0x314e3242, h[1], h[2], h[3], h[4], h[5]], '<i4').tobytes() + w.astype('<f2').tobytes()
open(sys.argv[2], 'wb').write(o); print(len(o), 'bytes, network', list(h[1:]), 'largest', abs(w).max(), 'units adjusted', int((s > 1).sum()))
