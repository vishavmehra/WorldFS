/* qnx/eyes/cluster.c -- footprint grid and Euclidean clustering over caller buffers (pure).
 * technical-doc 5.3.
 *
 * The table is an open-addressing hash in a caller array, so there is no allocation and the
 * cost is linear in the number of points. Its cells are columns: WFS_VOXEL_M squares of the
 * plane, each holding the lowest and highest point above it. Two columns that touch (8
 * neighbours) join when their height ranges come within WFS_CLUSTER_ZGAP_M. A box's side faces,
 * seen off-axis, are sparse in height but stand on the edge of the top face's footprint, so
 * they join the top and the box is one cluster; two things at different heights over the same
 * ground (an arm above an object) stay apart. Two things closer together than WFS_VOXEL_M end
 * up in one cluster: a known limit. */
#include "geom.h"

#define KEY_OFF    (1 << 20)               /* grid coordinates are stored offset to be >= 0 */
#define KEY_MAX    ((1 << 21) - 1)
#define KEY_EMPTY  UINT64_MAX
#define SLOT_NONE  UINT32_MAX

/* wfs_voxel_t.cluster once labelled: a value >= 0 is the kept cluster's index. While the voxels
 * are being joined the field holds the union-find parent instead. */
enum { VOX_UNSEEN = -1, VOX_DROPPED = -2 };

static int above_support(const wfs_plane_t *planes, int np, const wfs_pt_t *p) {
    for (int i = 0; i < np; i++) {
        if (plane_get_height(&planes[i], p) > WFS_PLANE_TOL_M) {
            return 1;
        }
    }
    return 0;
}

static uint64_t pack_key(int64_t ix, int64_t iy) {
    return ((uint64_t)ix << 42) | ((uint64_t)iy << 21);
}

/* Grid index of coordinate v (metres): floor(v / WFS_VOXEL_M), by truncation and a step down for
 * negatives, which is cheaper than a floor() call per coordinate. -1 when the index would not fit
 * the 21-bit key, or v is not a number. */
static int grid_index(double v, int64_t *idx) {
    const double g = v * (1.0 / WFS_VOXEL_M);
    if (!(g > -(double)KEY_OFF && g < (double)(KEY_MAX - KEY_OFF))) {
        return -1;
    }
    int64_t i = (int64_t)g;
    *idx = (i - (g < (double)i)) + KEY_OFF;
    return 0;
}

/* -1 if the point is outside the 21-bit grid (about 5 km at 5 mm), which no real frame is. */
static int point_key(const wfs_pt_t *p, uint64_t *key) {
    int64_t ix, iy;
    if (grid_index(p->x, &ix) != 0 || grid_index(p->y, &iy) != 0 || !(fabsf(p->z) < 1e6f)) {
        return -1;
    }
    *key = pack_key(ix, iy);
    return 0;
}

static uint32_t slot_of(const wfs_cluster_ws_t *ws, uint64_t key) {
    return (uint32_t)((key * 0x9E3779B97F4A7C15ULL) >> 32) & (ws->vox_cap - 1);
}

static uint32_t vox_find(const wfs_cluster_ws_t *ws, uint64_t key) {
    uint32_t i = slot_of(ws, key);
    for (uint32_t probe = 0; probe < ws->vox_cap; probe++) {
        if (ws->vox[i].key == KEY_EMPTY) {
            return SLOT_NONE;
        }
        if (ws->vox[i].key == key) {
            return i;
        }
        i = (i + 1) & (ws->vox_cap - 1);
    }
    return SLOT_NONE;
}

/* Slot of key, adding it if new. SLOT_NONE when the table is three quarters full. */
static uint32_t vox_insert(wfs_cluster_ws_t *ws, uint64_t key) {
    uint32_t i = slot_of(ws, key);
    while (ws->vox[i].key != KEY_EMPTY) {
        if (ws->vox[i].key == key) {
            return i;
        }
        i = (i + 1) & (ws->vox_cap - 1);
    }
    if (ws->nvox >= ws->vox_cap - ws->vox_cap / 4) {
        return SLOT_NONE;
    }
    ws->vox[i].key = key;
    ws->vox[i].cluster = VOX_UNSEEN;
    ws->vox[i].count = 0;
    ws->vox[i].zlo = INFINITY;
    ws->vox[i].zhi = -INFINITY;
    ws->nvox++;
    return i;
}

/* Voxels are joined with a union-find kept in wfs_voxel_t.cluster (the parent slot), always
 * hanging the higher slot under the lower one, so a component's root is its lowest slot. */
static uint32_t uf_find(wfs_voxel_t *v, uint32_t s) {
    while ((uint32_t)v[s].cluster != s) {
        v[s].cluster = v[(uint32_t)v[s].cluster].cluster;          /* path halving */
        s = (uint32_t)v[s].cluster;
    }
    return s;
}

static void uf_join(wfs_voxel_t *v, uint32_t a, uint32_t b) {
    a = uf_find(v, a);
    b = uf_find(v, b);
    if (a != b) {
        v[a > b ? a : b].cluster = (int32_t)(a < b ? a : b);
    }
}

/* Two columns join when their height ranges, each widened by WFS_CLUSTER_ZGAP_M, overlap. */
static int ranges_meet(const wfs_voxel_t *a, const wfs_voxel_t *b) {
    return a->zlo - WFS_CLUSTER_ZGAP_M <= b->zhi && b->zlo - WFS_CLUSTER_ZGAP_M <= a->zhi;
}

/* Joins every column to its touching neighbours (8 of them, each pair looked at once from its
 * lower end: 4 look-ups per column). */
static void join_touching(wfs_cluster_ws_t *ws) {
    static const int step[4][2] = { { 0, 1 }, { 1, -1 }, { 1, 0 }, { 1, 1 } };
    for (uint32_t s = 0; s < ws->vox_cap; s++) {
        if (ws->vox[s].key != KEY_EMPTY) {
            ws->vox[s].cluster = (int32_t)s;
        }
    }
    for (uint32_t s = 0; s < ws->vox_cap; s++) {
        if (ws->vox[s].key == KEY_EMPTY) {
            continue;
        }
        const int64_t ix = (int64_t)((ws->vox[s].key >> 42) & KEY_MAX);
        const int64_t iy = (int64_t)((ws->vox[s].key >> 21) & KEY_MAX);
        for (int k = 0; k < 4; k++) {
            const int64_t nx = ix + step[k][0], ny = iy + step[k][1];
            if (ny < 0 || nx > KEY_MAX || ny > KEY_MAX) {
                continue;                              /* off the grid */
            }
            const uint32_t t = vox_find(ws, pack_key(nx, ny));
            if (t != SLOT_NONE && ranges_meet(&ws->vox[s], &ws->vox[t])) {
                uf_join(ws->vox, s, t);
            }
        }
    }
}

/* Labels every component with its rank among the candidates (point count in range), in order of
 * the root's slot. Returns how many candidates there are; no cap is applied here, because
 * whether a candidate is an object is only known from its size, measured afterwards. */
static int label_components(wfs_cluster_ws_t *ws) {
    join_touching(ws);
    for (uint32_t s = 0; s < ws->vox_cap; s++) {           /* point totals gather at the roots */
        if (ws->vox[s].key != KEY_EMPTY) {
            const uint32_t r = uf_find(ws->vox, s);
            if (r != s) {
                ws->vox[r].count += ws->vox[s].count;
            }
        }
    }
    int ncand = 0;
    for (uint32_t s = 0; s < ws->vox_cap; s++) {           /* roots, lowest slot first, in the */
        if (ws->vox[s].key == KEY_EMPTY || (uint32_t)ws->vox[s].cluster != s) {   /* BFS order */
            continue;
        }
        const uint32_t total = ws->vox[s].count;
        int id = VOX_DROPPED;
        if (total >= WFS_CLUSTER_MIN_PTS && total <= WFS_CLUSTER_MAX_PTS) {
            id = ncand++;
        }
        ws->vox[s].count = (uint32_t)(id - VOX_DROPPED);   /* the root's count holds its label, */
                                                          /* shifted to be >= 0 */
    }
    for (uint32_t s = 0; s < ws->vox_cap; s++) {           /* every voxel takes its root's label */
        if (ws->vox[s].key != KEY_EMPTY) {
            const uint32_t r = uf_find(ws->vox, s);
            if (r != s) {
                ws->vox[s].count = ws->vox[r].count;
            }
        }
    }
    for (uint32_t s = 0; s < ws->vox_cap; s++) {
        if (ws->vox[s].key != KEY_EMPTY) {
            ws->vox[s].cluster = (int32_t)ws->vox[s].count + VOX_DROPPED;
        }
    }
    return ncand;
}

/* Index of the kept cluster point i belongs to, or -1. When `cached`, the first pass left the
 * point's voxel slot in ws->queue[i], so nothing is recomputed. */
static int cluster_of(const wfs_cluster_ws_t *ws, const wfs_plane_t *planes, int np, int cached,
                      size_t i, const wfs_pt_t *p) {
    uint32_t s;
    if (cached) {
        s = ws->queue[i];
    } else {
        uint64_t key;
        if (!above_support(planes, np, p) || point_key(p, &key) != 0) {
            return -1;
        }
        s = vox_find(ws, key);
    }
    return s == SLOT_NONE ? -1 : ws->vox[s].cluster;
}

static void reset_clusters(wfs_cluster_t *clusters, int m) {
    for (int id = 0; id < m; id++) {
        clusters[id].first = 0;
        clusters[id].count = 0;
        for (int a = 0; a < 3; a++) {
            clusters[id].lo[a] = 1e30f;
            clusters[id].hi[a] = -1e30f;
        }
    }
}

/* Raw point count and bounding box of the clusters with labels base .. base + m - 1, into
 * clusters[0 .. m). */
static void tally_points(const wfs_cluster_ws_t *ws, const wfs_pt_t *pts, size_t n,
                         const wfs_plane_t *planes, int np, int cached, int base, int m,
                         wfs_cluster_t *clusters) {
    reset_clusters(clusters, m);
    for (size_t i = 0; i < n; i++) {
        const int id = cluster_of(ws, planes, np, cached, i, &pts[i]) - base;
        if (id < 0 || id >= m) {
            continue;
        }
        const float c[3] = { pts[i].x, pts[i].y, pts[i].z };
        clusters[id].count++;
        for (int a = 0; a < 3; a++) {
            clusters[id].lo[a] = c[a] < clusters[id].lo[a] ? c[a] : clusters[id].lo[a];
            clusters[id].hi[a] = c[a] > clusters[id].hi[a] ? c[a] : clusters[id].hi[a];
        }
    }
}

/* An object's longest bounding-box side is within WFS_OBJ_MIN_M .. WFS_OBJ_MAX_M. */
static int size_ok(const wfs_cluster_t *c) {
    double ext = 0.0;
    for (int a = 0; a < 3; a++) {
        double e = c->hi[a] - c->lo[a];
        ext = e > ext ? e : ext;
    }
    return ext >= WFS_OBJ_MIN_M && ext <= WFS_OBJ_MAX_M;
}

/* Drops clusters whose longest side is out of range (count = 0 marks a dropped one) and
 * gives the others their place in the output array. */
static void filter_and_place(wfs_cluster_t *clusters, int ncand) {
    uint32_t next = 0;
    for (int id = 0; id < ncand; id++) {
        if (!size_ok(&clusters[id])) {
            clusters[id].count = 0;
            continue;
        }
        clusters[id].first = next;
        next += clusters[id].count;
    }
}

/* More candidates than max_clusters: the size filter comes first and the cap after it, so
 * specks and walls cannot crowd real objects out. The candidates are measured max_clusters at a
 * time; each batch's survivors are relabelled 0, 1, 2 ... (new labels never reach the next
 * batch's range), and those past the cap are dropped. Returns the number kept. */
static int filter_then_cap(wfs_cluster_ws_t *ws, const wfs_pt_t *pts, size_t n,
                           const wfs_plane_t *planes, int np, int cached, wfs_cluster_t *clusters,
                           int max_clusters, int ncand) {
    int next = 0;
    for (int base = 0; base < ncand; base += max_clusters) {
        const int m = ncand - base < max_clusters ? ncand - base : max_clusters;
        tally_points(ws, pts, n, planes, np, cached, base, m, clusters);
        for (int j = 0; j < m; j++) {                  /* first: the new label, or -1 */
            clusters[j].first = size_ok(&clusters[j]) && next < max_clusters
                                    ? (uint32_t)next++ : UINT32_MAX;
        }
        for (uint32_t s = 0; s < ws->vox_cap; s++) {
            const int old = ws->vox[s].cluster;
            if (ws->vox[s].key != KEY_EMPTY && old >= base && old < base + m) {
                const uint32_t nl = clusters[old - base].first;
                ws->vox[s].cluster = nl == UINT32_MAX ? VOX_DROPPED : (int32_t)nl;
            }
        }
    }
    return next;
}

int cluster_find_objects(const wfs_pt_t *pts, size_t n, const wfs_plane_t *planes, int nplanes,
                         wfs_cluster_ws_t *ws, wfs_pt_t *out, wfs_cluster_t *clusters,
                         int max_clusters) {
    if (ws == NULL || ws->vox == NULL || ws->queue == NULL || ws->vox_cap < 8 ||
        (ws->vox_cap & (ws->vox_cap - 1)) != 0 || (pts == NULL && n > 0) || out == NULL ||
        clusters == NULL || max_clusters <= 0 || nplanes < 0 || (nplanes > 0 && planes == NULL)) {
        return -2;
    }
    ws->nvox = 0;
    if (nplanes == 0 || n == 0) {
        return 0;
    }
    for (uint32_t i = 0; i < ws->vox_cap; i++) {
        ws->vox[i].key = KEY_EMPTY;
    }
    const int cached = n <= ws->vox_cap;     /* the queue is free after the first pass: use it */
    for (size_t i = 0; i < n; i++) {                           /* column downsample */
        uint64_t key;
        uint32_t s = SLOT_NONE;
        if (above_support(planes, nplanes, &pts[i]) && point_key(&pts[i], &key) == 0) {
            s = vox_insert(ws, key);
            if (s == SLOT_NONE) {
                return -1;
            }
            ws->vox[s].count++;
            ws->vox[s].zlo = pts[i].z < ws->vox[s].zlo ? pts[i].z : ws->vox[s].zlo;
            ws->vox[s].zhi = pts[i].z > ws->vox[s].zhi ? pts[i].z : ws->vox[s].zhi;
        }
        if (cached) {
            ws->queue[i] = s;
        }
    }
    const int ncand = label_components(ws);
    int nkept = ncand;
    if (ncand > max_clusters) {
        nkept = filter_then_cap(ws, pts, n, planes, nplanes, cached, clusters, max_clusters,
                                ncand);
    }
    tally_points(ws, pts, n, planes, nplanes, cached, 0, nkept, clusters);
    filter_and_place(clusters, nkept);
    for (size_t i = 0; i < n; i++) {                           /* copy points, grouped */
        int id = cluster_of(ws, planes, nplanes, cached, i, &pts[i]);
        if (id >= 0 && id < nkept && clusters[id].count > 0) {
            out[clusters[id].first++] = pts[i];
        }
    }
    int kept = 0;                                              /* first was a write cursor */
    for (int id = 0; id < nkept; id++) {
        if (clusters[id].count > 0) {
            clusters[id].first -= clusters[id].count;
            clusters[kept++] = clusters[id];
        }
    }
    return kept;
}
