# A trained network made wider without changing what it says: widen.py <in> <out> <w1> <w2> <w3>, each a whole number of
# times its width now. Every neuron becomes several alike (a little noise, so they can part ways), sharing its weight.
import sys, numpy as np
b = open(sys.argv[1], 'rb').read(); h = np.frombuffer(b, '<i4', 6); w = np.frombuffer(b, '<f4', offset=24).copy(); assert h[0] == 0x32473243
nin, w1, w2, w3, nout = map(int, h[1:]); W = list(map(int, sys.argv[3:6])); rng = np.random.default_rng(1); at = 0
def take(*s):
    global at
    n = int(np.prod(s)); x = w[at:at + n].reshape(s); at += n; return x
A, a, B, bb, C, c, D, d = take(nin, w1), take(w1), take(w1, w2), take(w2), take(w2, w3), take(w3), take(nout, w3), take(nout)
k1, k2, k3 = W[0] // w1, W[1] // w2, W[2] // w3; assert k1 * w1 == W[0] and k2 * w2 == W[1] and k3 * w3 == W[2]
noisy = lambda x, k: x if k == 1 else x + rng.normal(0, 0.02 * x.std() + 1e-9, x.shape).astype('f4')
A, a = noisy(np.tile(A, (1, k1)), k1), np.tile(a, k1)
B, bb = noisy(np.tile(np.tile(B, (k1, 1)) / k1, (1, k2)), k1 * k2), np.tile(bb, k2)
C, c = noisy(np.tile(np.tile(C, (k2, 1)) / k2, (1, k3)), k2 * k3), np.tile(c, k3)
D = noisy(np.tile(D, (1, k3)) / k3, k3)
o = np.concatenate([x.ravel() for x in (A, a, B, bb, C, c, D, d)]).astype('<f4'); o = np.concatenate([o, np.zeros(nin * W[0] + W[0] + W[0] * W[1] + W[1] + W[1] * W[2] + W[2] + nout * W[2] + 16 - len(o), '<f4')])
open(sys.argv[2], 'wb').write(np.array([h[0], nin, *W, nout], '<i4').tobytes() + o.tobytes()); print('widened to', W)
