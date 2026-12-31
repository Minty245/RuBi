# Test picture as RGBA16F, W x 4W: fine coloured detail in every view (what 4:2:0 loses), gradients, noise. atlas.py W out
import sys, numpy as np
W = int(sys.argv[1]); H = 4 * W; y, x = np.mgrid[0:H, 0:W]; a = np.zeros((H, W, 4), np.float16); r = np.random.default_rng(1)
s = (x // 2 + y // 2) % 2; b = (x // 128 + y // 128) % 3
a[..., 0] = np.where(b == 0, np.where(s, .95, .05), np.where(b == 1, x / W, .8)); a[..., 1] = np.where(b == 0, .1, np.where(b == 1, (y % W) / W, np.where(s, .7, .2)))
a[..., 2] = np.where(b == 0, np.where(s, .1, .9), np.where(b == 1, .5, r.random((H, W)))); a[..., 3] = 1
a.tofile(sys.argv[2])
