# A trained network (train.cpp's net.bin, 32-bit numbers) as the page loads it (16-bit): pack.py <in> <out>
import sys, numpy as np
b = open(sys.argv[1], 'rb').read(); h = np.frombuffer(b, '<i4', 6); w = np.frombuffer(b, '<f4', offset=24)
assert h[0] == 0x32473243; assert np.isfinite(w).all() and abs(w).max() < 60000
k = (h[1] + 1) * h[2]; assert abs(w[:k]).max() < 16 and abs(w[k:k + h[2] * h[3]]).max() < 1   # (net.h netShort: the page keeps them in 16 bits)
o = np.array([0x314e3242, h[1], h[2], h[3], h[4], h[5]], '<i4').tobytes() + w.astype('<f2').tobytes()
open(sys.argv[2], 'wb').write(o); print(len(o), 'bytes, network', list(h[1:]), 'largest', abs(w).max())
