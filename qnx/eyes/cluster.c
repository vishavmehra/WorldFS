/* qnx/eyes/cluster.c -- voxel grid and Euclidean clustering over caller buffers (pure).
 * technical-doc 5.3.
 *
 * The voxel table is an open-addressing hash in a caller array, so there is no allocation and
 * the cost is linear in the number of points. Voxels join when they touch (26 neighbours), so
 * two things closer together than WFS_VOXEL_M end up in one cluster: a known limit. */
#include "geom.h"

#define KEY_OFF    (1 << 20)               /* grid coordinates are stored offset to be >= 0 */
#define KEY_MAX    ((1 << 21) - 1)
#define KEY_EMPTY  UINT64_MAX
#define SLOT_NONE  UINT32_MAX

/* wfs_voxel_t.cluster while clustering: a value >= 0 is the kept cluster's index. */
enum { VOX_UNSEEN = -1, VOX_DROPPED = -2, VOX_PENDING = -3 };

static int above_support(const wfs_plane_t *planes, int np, const wfs_pt_t *p) {
    for (int i = 0; i < np; i++) {
        if (plane_get_height(&planes[i], p) > WFS_PLANE_TOL_M) {
            return 1;
        }
    }
    return 0;
}

static uint64_t pack_key(int64_t ix, int64_t iy, int64_t iz) {
    return ((uint64_t)ix << 42) | ((uint64_t)iy << 21) | (uint64_t)iz;
}

/* -1 if the point is outside the 21-bit grid (about 5 km at 5 mm), which no real frame is. */
static int point_key(const wfs_pt_t *p, uint64_t *key) {
    const double inv = 1.0 / WFS_VOXEL_M;
    int64_t ix = (int64_t)floor(p->x * inv) + KEY_OFF;
    int64_t iy = (int64_t)floor(p->y * inv) + KEY_OFF;
    int64_t iz = (int64_t)floor(p->z * inv) + KEY_OFF;
    if (ix < 0 || iy < 0 || iz < 0 || ix > KEY_MAX || iy > KEY_MAX || iz > KEY_MAX) {
        return -1;
    }
    *key = pack_key(ix, iy, iz);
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
    ws->nvox++;
    return i;
}

/* Breadth-first over touching voxels. Returns the points in the component; the voxels it
 * visited are queue[*qs .. *qe), left PENDING for the caller to label. */
static uint32_t grow_component(wfs_cluster_ws_t *ws, uint32_t start, uint32_t *qe) {
    uint32_t head = *qe, total = 0;
    ws->queue[(*qe)++] = start;
    ws->vox[start].cluster = VOX_PENDING;
    while (head < *qe) {
        uint32_t cur = ws->queue[head++];
        uint64_t key = ws->vox[cur].key;
        int64_t ix = (int64_t)((key >> 42) & KEY_MAX), iy = (int64_t)((key >> 21) & KEY_MAX);
        int64_t iz = (int64_t)(key & KEY_MAX);
        total += ws->vox[cur].count;
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                for (int dz = -1; dz <= 1; dz++) {
                    int64_t nx = ix + dx, ny = iy + dy, nz = iz + dz;
                    if ((dx | dy | dz) == 0 || nx < 0 || ny < 0 || nz < 0 ||
                        nx > KEY_MAX || ny > KEY_MAX || nz > KEY_MAX) {
                        continue;
                    }
                    uint32_t s = vox_find(ws, pack_key(nx, ny, nz));
                    if (s != SLOT_NONE && ws->vox[s].cluster == VOX_UNSEEN) {
                        ws->vox[s].cluster = VOX_PENDING;
                        ws->queue[(*qe)++] = s;
                    }
                }
            }
        }
    }
    return total;
}

/* Labels every component; returns how many candidates (by point count) were kept. */
static int label_components(wfs_cluster_ws_t *ws, wfs_cluster_t *clusters, int max_clusters) {
    int ncand = 0;
    uint32_t qe = 0;
    for (uint32_t s = 0; s < ws->vox_cap; s++) {
        if (ws->vox[s].key == KEY_EMPTY || ws->vox[s].cluster != VOX_UNSEEN) {
            continue;
        }
        uint32_t qs = qe;
        uint32_t total = grow_component(ws, s, &qe);
        int id = VOX_DROPPED;
        if (total >= WFS_CLUSTER_MIN_PTS && total <= WFS_CLUSTER_MAX_PTS && ncand < max_clusters) {
            id = ncand++;
            clusters[id].first = 0;
            clusters[id].count = 0;
            for (int a = 0; a < 3; a++) {
                clusters[id].lo[a] = 1e30f;
                clusters[id].hi[a] = -1e30f;
            }
        }
        for (uint32_t q = qs; q < qe; q++) {
            ws->vox[ws->queue[q]].cluster = id;
        }
    }
    return ncand;
}

/* Index of the kept cluster this point belongs to, or -1. */
static int cluster_of(const wfs_cluster_ws_t *ws, const wfs_plane_t *planes, int np,
                      const wfs_pt_t *p) {
    uint64_t key;
    if (!above_support(planes, np, p) || point_key(p, &key) != 0) {
        return -1;
    }
    uint32_t s = vox_find(ws, key);
    return s == SLOT_NONE ? -1 : ws->vox[s].cluster;
}

/* Raw point count and bounding box of each kept cluster. */
static void tally_points(const wfs_cluster_ws_t *ws, const wfs_pt_t *pts, size_t n,
                         const wfs_plane_t *planes, int np, wfs_cluster_t *clusters) {
    for (size_t i = 0; i < n; i++) {
        int id = cluster_of(ws, planes, np, &pts[i]);
        if (id < 0) {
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

/* Drops clusters whose longest side is out of range (count = 0 marks a dropped one) and
 * gives the others their place in the output array. */
static void filter_and_place(wfs_cluster_t *clusters, int ncand) {
    uint32_t next = 0;
    for (int id = 0; id < ncand; id++) {
        double ext = 0.0;
        for (int a = 0; a < 3; a++) {
            double e = clusters[id].hi[a] - clusters[id].lo[a];
            ext = e > ext ? e : ext;
        }
        if (ext < WFS_OBJ_MIN_M || ext > WFS_OBJ_MAX_M) {
            clusters[id].count = 0;
            continue;
        }
        clusters[id].first = next;
        next += clusters[id].count;
    }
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
    for (size_t i = 0; i < n; i++) {                           /* voxel downsample */
        uint64_t key;
        if (!above_support(planes, nplanes, &pts[i]) || point_key(&pts[i], &key) != 0) {
            continue;
        }
        uint32_t s = vox_insert(ws, key);
        if (s == SLOT_NONE) {
            return -1;
        }
        ws->vox[s].count++;
    }
    int ncand = label_components(ws, clusters, max_clusters);
    tally_points(ws, pts, n, planes, nplanes, clusters);
    filter_and_place(clusters, ncand);
    for (size_t i = 0; i < n; i++) {                           /* copy points, grouped */
        int id = cluster_of(ws, planes, nplanes, &pts[i]);
        if (id >= 0 && clusters[id].count > 0) {
            out[clusters[id].first++] = pts[i];
        }
    }
    int kept = 0;                                              /* first was a write cursor */
    for (int id = 0; id < ncand; id++) {
        if (clusters[id].count > 0) {
            clusters[id].first -= clusters[id].count;
            clusters[kept++] = clusters[id];
        }
    }
    return kept;
}
