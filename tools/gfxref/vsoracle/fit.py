import sys, subprocess, math
# fit.py LOG FS FRAME K BIN VERTS : the game's vertex shader on every model vertex, then the affine map world = A v + b fitted to it
log, fs, frame, k, binp, vf = sys.argv[1:7]
out = subprocess.run([sys.executable, __import__('os').path.join(__import__('os').path.dirname(__file__), 'runvs.py'), log, fs, frame, k, binp, vf, 'q'], capture_output=True, text=True).stdout
W = [tuple(map(float, l.split())) for l in out.splitlines() if l.strip()]
V = [tuple(map(float, l.split()[:3])) for l in open(vf)]
def solve(A, b):
    n = len(A); A = [row[:] + [b[i]] for i, row in enumerate(A)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(A[r][c])); A[c], A[p] = A[p], A[c]
        for r in range(n):
            if r != c:
                f = A[r][c] / A[c][c]
                A[r] = [x - f * y for x, y in zip(A[r], A[c])]
    return [A[i][n] / A[i][i] for i in range(n)]
X = [list(v) + [1.0] for v in V]
N = [[sum(x[i] * x[j] for x in X) for j in range(4)] for i in range(4)]
A = []
for ax in range(3):
    r = [sum(x[i] * w[ax] for x, w in zip(X, W)) for i in range(4)]
    A.append(solve(N, r))
res = max(math.dist([sum(A[a][i] * x[i] for i in range(4)) for a in range(3)], w) for x, w in zip(X, W))
print('A rows:', ' | '.join(' '.join('%.4f' % c for c in row) for row in A), ' max residual %.4f' % res)
cn = [math.sqrt(sum(A[a][c] ** 2 for a in range(3))) for c in range(3)]
print('column norms (scale along model x, y, z): %.4f %.4f %.4f' % tuple(cn))
U = [[A[a][c] / cn[c] for c in range(3)] for a in range(3)]
print('unit columns:', ' | '.join('%.4f %.4f %.4f' % (U[0][c], U[1][c], U[2][c]) for c in range(3)), ' origin %.3f %.3f %.3f' % (A[0][3], A[1][3], A[2][3]))
lo = [min(w[a] for w in W) for a in range(3)]; hi = [max(w[a] for w in W) for a in range(3)]
print('world bbox %.2f %.2f %.2f .. %.2f %.2f %.2f' % (*lo, *hi))
