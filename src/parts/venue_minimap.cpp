// Part of NFSU2SplitScreen.cpp: Free Run minimaps at the closed venues.
// Included by NFSU2SplitScreen.cpp in a fixed order (one translation unit); not compiled on its own.

// A venue's Free Run runs on its base track (4300, 4600, 4700), whose TRACKMAP is a zoomed-out region map (Street X's
// 4600 is blank). The venue's race layouts share one map frame and draw their own route on it, so their union is a map
// of every road of the venue. While the cars are placed (StartSpots, loading screen) a worker thread builds it from the
// installed TRACKMAP<layout>.BIN files, so map mods apply. VenueMinimap (each minimap update) then puts it in place of
// the base track's map texture and gives the minimap manager a copy of the base track's record with the layouts' frame
// and zoom.
//
// Each layout draws its route white with a soft shadow over the same grey roads. Per layout, first its start line
// marks (ticks across the road at its Forward/BackwardStartLine markers) are repainted (EraseStartMark): in a box
// around the marker (45 px along the road, 140 px across, at 2048 px and tick 1), the white that doesn't survive an
// opening with a 110 px line along the road (the road does, the tick across it doesn't), grown by 2 px and then 12 px
// for its border and shadow, takes the road's white where this layout's road runs (its road closed across the tick,
// plus the other layouts' road layer joined to it), else the other layouts' median.
// Then per pixel the brightest (W) and darkest (D) layout pixel are blended by W's brightness, so routes stay white
// and their shadows stay. Dividers (dark lines inside a layout's white road) stay dark where every layout that is
// white there has its own divider close by. The layouts are decoded twice, one at a time: pass 1 keeps only every
// layout's pixels around the marks (for the median), pass 2 repaints and accumulates.
#define FN_TRACK_RECORD     0x5D3E40   // uint8_t* __cdecl (track id): the track table record
#define TRACK_RECORD_SIZE   0x128
#define TRACK_REGION        0x40       // char[]: the region folder (ROUTES<region>)
#define TRACK_MAP_LEFT      0xAC       // the TRACKMAP's frame: left x, top y, size (metres)
#define TRACK_MAP_TOP       0xB0
#define TRACK_MAP_SIZE      0xB4
#define TRACK_MAP_ZOOM      0xC0       // minimap zoom (1.0 on race layouts, 1.5 / 3.0 on 4600 / 4300)
#define MM_TRACK_RECORD     0x14       // minimap manager: the current track's record, kept while its +0x8A id matches
#define TRACKMAP_WIDTH      0x128      // TRACKMAP<id>.BIN (a TPK with one texture): width, height u16
#define TRACKMAP_FOURCC     0x17C      // DXT3 (the game's) or DXT5 (map mods)
#define TRACKMAP_PIXELS     0x300
#define MARKERS_CHUNK       0x34146    // TrackPosMarkersAll.bin: 8 bytes padding, then 48-byte records
#define MARKER_SIZE         48         // +0x08 name hash, +0x10 x, y, z, +0x20 heading word, +0x24 track id
#define VENUE_MAX_LAYOUTS   16

struct VenueJob {
    const FreeRunStart* venue;
    int count;
    uint16_t ids[VENUE_MAX_LAYOUTS];
    float frame[3];                     // left, top, size (the layouts share it)
    char region[32];
    uint32_t lineHash[2];               // ForwardStartLine, BackwardStartLine
};
static VenueJob g_vmJob;
static volatile LONG g_vmBusy;          // a worker is building g_vmJob
static const FreeRunStart* g_vmBuilt;   // whose union g_vmPixels holds (written by the worker before g_vmBusy = 0)
static std::vector<uint32_t> g_vmPixels;   // ARGB, g_vmWidth square
static int g_vmWidth;
static char g_vmReport[200];            // the worker's result line, logged by the main thread
static volatile LONG g_vmReportReady;
static IDirect3DTexture9* g_vmTexture;  // the union texture in the base map's slot (the game releases it with its own)
static const FreeRunStart* g_vmTextureFor;
static uint8_t g_vmRecord[TRACK_RECORD_SIZE];

static bool VenueReadFile(const char* path, std::vector<uint8_t>& out) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") || !f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(size > 0 ? size : 0);
    bool ok = size > 0 && fread(out.data(), 1, size, f) == static_cast<size_t>(size);
    fclose(f);
    return ok;
}

static int TrackMapWidth(const std::vector<uint8_t>& d) {
    if (d.size() < TRACKMAP_PIXELS) return 0;
    int w = *reinterpret_cast<const uint16_t*>(&d[TRACKMAP_WIDTH]), h = *reinterpret_cast<const uint16_t*>(&d[TRACKMAP_WIDTH + 2]);
    bool dxt3 = !memcmp(&d[TRACKMAP_FOURCC], "DXT3", 4), dxt5 = !memcmp(&d[TRACKMAP_FOURCC], "DXT5", 4);
    if (w != h || w < 64 || w > 4096 || (w & 3) || !(dxt3 || dxt5)) return 0;
    return d.size() >= TRACKMAP_PIXELS + static_cast<size_t>(w) * w ? w : 0;   // 16 bytes per 4x4 block
}

static uint32_t Rgb565(uint32_t c) {
    uint32_t r = (c >> 11 & 31) * 255 / 31, g = (c >> 5 & 63) * 255 / 63, b = (c & 31) * 255 / 31;
    return r << 16 | g << 8 | b;
}

// The file's texture into out (w x w ARGB), scaled to w (nearest) when its own size differs; returns its own size.
static int DecodeTrackMap(int id, int w, std::vector<uint32_t>& out) {
    char path[64];
    sprintf_s(path, "TRACKS\\TRACKMAP%d.BIN", id);
    std::vector<uint8_t> d;
    int sw = VenueReadFile(path, d) ? TrackMapWidth(d) : 0;
    if (!sw) return 0;
    bool dxt5 = !memcmp(&d[TRACKMAP_FOURCC], "DXT5", 4);
    std::vector<uint32_t> src(static_cast<size_t>(sw) * sw);
    const uint8_t* b = &d[TRACKMAP_PIXELS];
    for (int by = 0; by < sw / 4; ++by)
        for (int bx = 0; bx < sw / 4; ++bx, b += 16) {
            uint32_t c0 = b[8] | b[9] << 8, c1 = b[10] | b[11] << 8, p[4];
            p[0] = Rgb565(c0), p[1] = Rgb565(c1);
            for (int ch = 0; ch < 24; ch += 8) {
                uint32_t v0 = p[0] >> ch & 255, v1 = p[1] >> ch & 255;
                if (!ch) p[2] = p[3] = 0;
                p[2] |= (2 * v0 + v1) / 3 << ch, p[3] |= (v0 + 2 * v1) / 3 << ch;
            }
            uint32_t sel = b[12] | b[13] << 8 | b[14] << 16 | static_cast<uint32_t>(b[15]) << 24;
            uint32_t alpha[8] = {b[0], b[1]};
            uint64_t aidx = 0;
            if (dxt5) {
                for (int i = 0; i < 6; ++i) aidx |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
                if (alpha[0] > alpha[1])
                    for (int k = 1; k < 7; ++k) alpha[1 + k] = ((7 - k) * alpha[0] + k * alpha[1]) / 7;
                else {
                    for (int k = 1; k < 5; ++k) alpha[1 + k] = ((5 - k) * alpha[0] + k * alpha[1]) / 5;
                    alpha[6] = 0, alpha[7] = 255;
                }
            }
            for (int i = 0; i < 16; ++i) {
                uint32_t a = dxt5 ? alpha[aidx >> (3 * i) & 7] : (b[i / 2] >> (4 * (i & 1)) & 15) * 17;
                src[static_cast<size_t>(by * 4 + i / 4) * sw + bx * 4 + i % 4] = a << 24 | p[sel >> (2 * i) & 3];
            }
        }
    out.resize(static_cast<size_t>(w) * w);
    for (int y = 0; y < w; ++y)
        for (int x = 0; x < w; ++x)
            out[static_cast<size_t>(y) * w + x] = src[static_cast<size_t>(y * sw / w) * sw + x * sw / w];
    return sw;
}

static int Luma(uint32_t c) { return (c >> 16 & 255) + (c >> 8 & 255) + (c & 255); }

// d = each pixel's L1 distance (4-neighbour steps) to the nearest set pixel of src, capped at 255.
static void DistanceL1(const uint8_t* src, uint8_t* d, int w, int h) {
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int i = y * w + x, v = src[i] ? 0 : 255;
            if (x > 0) v = (std::min)(v, d[i - 1] + 1);
            if (y > 0) v = (std::min)(v, d[i - w] + 1);
            d[i] = static_cast<uint8_t>(v);
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            int i = y * w + x, v = d[i];
            if (x + 1 < w) v = (std::min)(v, d[i + 1] + 1);
            if (y + 1 < h) v = (std::min)(v, d[i + w] + 1);
            d[i] = static_cast<uint8_t>(v);
        }
}

// dst = whether any (or all) pixels of the (2k+1)-square around each pixel are set; outside the image is unset.
static void SquareFilter(const uint8_t* src, uint8_t* dst, int w, int k, bool any) {
    std::vector<uint8_t> rows(static_cast<size_t>(w) * w);
    int need = any ? 1 : 2 * k + 1;
    for (int pass = 0; pass < 2; ++pass) {
        const uint8_t* in = pass ? rows.data() : src;
        uint8_t* out = pass ? dst : rows.data();
        int step = pass ? w : 1, lane = pass ? 1 : w;  // rows, then columns
        for (int l = 0; l < w; ++l) {
            const uint8_t* s = in + static_cast<size_t>(l) * lane;
            uint8_t* o = out + static_cast<size_t>(l) * lane;
            int c = 0;
            for (int x = 0; x <= k && x < w; ++x) c += s[static_cast<size_t>(x) * step];
            for (int x = 0; x < w; ++x) {
                o[static_cast<size_t>(x) * step] = c >= need;
                if (x + k + 1 < w) c += s[static_cast<size_t>(x + k + 1) * step];
                if (x - k >= 0) c -= s[static_cast<size_t>(x - k) * step];
            }
        }
    }
}

// A line of length len along direction (ca, -sa), as pixel offsets around its centre.
static std::vector<std::pair<int, int>> LineOffsets(float ca, float sa, float len) {
    std::vector<std::pair<int, int>> line;
    for (int i = 0, n = static_cast<int>(len * 2); i < n; ++i) {
        float t = -len / 2 + len * i / (n > 1 ? n - 1 : 1);
        std::pair<int, int> o(static_cast<int>(nearbyintf(ca * t)), static_cast<int>(nearbyintf(-sa * t)));
        if (std::find(line.begin(), line.end(), o) == line.end()) line.push_back(o);
    }
    return line;
}

// A start line mark: its window on the map and every layout's original pixels in that window.
struct VenueMark {
    int layout;
    float px, py, ca, sa;                // map position, road direction (cos, -sin)
    int x0, y0, ww, hh;
    std::vector<uint32_t> crops;         // layout j's window at j * ww * hh
};

// Removes one start line mark from st (layout m.layout's map, see the top of this file); marks its pixels in tz.
static int EraseStartMark(std::vector<uint32_t>& st, std::vector<uint8_t>& tz, int w, float f, int count,
                          const VenueMark& m) {
    int ww = m.ww, hh = m.hh, n = ww * hh;
    auto at = [&](int x, int y) -> uint32_t& { return st[static_cast<size_t>(m.y0 + y) * w + m.x0 + x]; };
    int g = (std::max)(1, static_cast<int>(12 * f));
    std::vector<uint8_t> white(n), keep(n), box(n), box2(n), rem(n), dist(n), zone(n), road(n);
    for (int y = 0; y < hh; ++y)
        for (int x = 0; x < ww; ++x) {
            int i = y * ww + x;
            white[i] = Luma(m.crops[static_cast<size_t>(m.layout) * n + i]) > 600;
            float dx = m.x0 + x - m.px, dy = m.y0 + y - m.py;
            float u = fabsf(dx * m.ca - dy * m.sa), v = fabsf(dx * m.sa + dy * m.ca);
            box[i] = u < 45 * f && v < 140 * f;
            box2[i] = u < 45 * f + g && v < 140 * f + g;
        }
    auto line = LineOffsets(m.ca, m.sa, 110 * f);  // opening: the road survives, the tick across it doesn't
    for (int y = 0; y < hh; ++y)
        for (int x = 0; x < ww; ++x) {
            bool fits = true;
            for (auto& o : line) {
                int u = x + o.first, v = y + o.second;
                if (u < 0 || v < 0 || u >= ww || v >= hh || !white[v * ww + u]) { fits = false; break; }
            }
            if (fits)
                for (auto& o : line) keep[(y + o.second) * ww + x + o.first] = 1;
        }
    for (int i = 0; i < n; ++i) rem[i] = white[i] && !keep[i] && box[i];
    DistanceL1(rem.data(), dist.data(), ww, hh);
    int grow = (std::max)(1, static_cast<int>(2 * f));
    for (int i = 0; i < n; ++i) rem[i] = dist[i] <= grow && box[i];
    DistanceL1(rem.data(), dist.data(), ww, hh);
    int zoned = 0;
    for (int i = 0; i < n; ++i) zoned += zone[i] = dist[i] <= g && box2[i] && !keep[i];
    if (!zoned) return 0;
    // The road through the mark: keep closed along the road (bridges the cut the tick's dark border made).
    auto bridge = LineOffsets(m.ca, m.sa, 80 * f);
    int pad = static_cast<int>(80 * f) + 2, ew = ww + 2 * pad, eh = hh + 2 * pad;
    std::vector<uint8_t> dil(static_cast<size_t>(ew) * eh);
    for (int y = 0; y < eh; ++y)
        for (int x = 0; x < ew; ++x) {
            uint8_t any = 0;
            for (auto& o : bridge) {
                int u = (std::min)((std::max)(x - pad + o.first, 0), ww - 1);
                int v = (std::min)((std::max)(y - pad + o.second, 0), hh - 1);
                if (keep[v * ww + u]) { any = 1; break; }
            }
            dil[static_cast<size_t>(y) * ew + x] = any;
        }
    for (int y = 0; y < hh; ++y)
        for (int x = 0; x < ww; ++x) {
            bool all = true;
            for (auto& o : bridge)
                if (!dil[static_cast<size_t>(y + pad + o.second) * ew + x + pad + o.first]) { all = false; break; }
            road[y * ww + x] = all;
        }
    uint64_t sum[3] = {}, kept = 0;                // the road's white, from this layout's own road here
    for (int y = 0; y < hh; ++y)
        for (int x = 0; x < ww; ++x)
            if (keep[y * ww + x]) {
                uint32_t c = at(x, y);
                sum[0] += c >> 16 & 255, sum[1] += c >> 8 & 255, sum[2] += c & 255, ++kept;
            }
    uint32_t wc = kept ? static_cast<uint32_t>(sum[0] / kept << 16 | sum[1] / kept << 8 | sum[2] / kept) : 0xFFFFFF;
    int others[VENUE_MAX_LAYOUTS], no = 0;
    for (int j = 0; j < count; ++j)
        if (j != m.layout || count == 1) others[no++] = j;
    // Under the mark: the other layouts' median pixel (by r+g+b), or the road's white where the road runs.
    std::vector<uint32_t> bg(n);
    std::vector<uint8_t> fill(n);                  // 1: candidate road pixel, 2: reached from the road
    std::vector<int> stack;
    for (int i = 0; i < n; ++i) {
        if (zone[i]) {
            uint32_t c[VENUE_MAX_LAYOUTS];
            for (int k = 0; k < no; ++k) c[k] = m.crops[static_cast<size_t>(others[k]) * n + i];
            std::sort(c, c + no, [](uint32_t a, uint32_t b) { return Luma(a) < Luma(b); });
            bg[i] = c[(no - 1) / 2];
        }
        fill[i] = road[i] || (zone[i] && Luma(bg[i]) >= 195);
        if (road[i] && zone[i]) fill[i] = 2, stack.push_back(i);
    }
    // The other layouts' road layer turns white only where it joins the road through the mark: a mark that
    // overhangs onto a separate road (with its own dark edge in between) leaves that road as it is.
    while (!stack.empty()) {
        int i = stack.back(), x = i % ww, y = i / ww;
        stack.pop_back();
        const int nb[4] = {x > 0 ? i - 1 : -1, x < ww - 1 ? i + 1 : -1, y > 0 ? i - ww : -1, y < hh - 1 ? i + ww : -1};
        for (int j : nb)
            if (j >= 0 && fill[j] == 1) fill[j] = 2, stack.push_back(j);
    }
    for (int y = 0; y < hh; ++y)
        for (int x = 0; x < ww; ++x) {
            int i = y * ww + x;
            if (!zone[i]) continue;
            uint32_t& p = at(x, y);
            p = (p & 0xFF000000) | ((fill[i] == 2 ? wc : bg[i]) & 0xFFFFFF);
            tz[static_cast<size_t>(m.y0 + y) * w + m.x0 + x] = 1;
        }
    return zoned;
}

static DWORD WINAPI VenueMinimapThread(void*) {
    const VenueJob& job = g_vmJob;
    DWORD t0 = GetTickCount();
    char path[MAX_PATH];
    struct Raw { float x, y; uint16_t heading; int layout; };
    std::vector<Raw> raw;
    sprintf_s(path, "TRACKS\\ROUTES%s\\TrackPosMarkersAll.bin", job.region);
    std::vector<uint8_t> d;
    if (VenueReadFile(path, d))
        for (size_t o = 0; o + 8 <= d.size();) {
            uint32_t id = *reinterpret_cast<uint32_t*>(&d[o]), size = *reinterpret_cast<uint32_t*>(&d[o + 4]);
            if (id == MARKERS_CHUNK)
                for (size_t r = o + 16; r + MARKER_SIZE <= o + 8 + size && r + MARKER_SIZE <= d.size(); r += MARKER_SIZE) {
                    uint32_t hash = *reinterpret_cast<uint32_t*>(&d[r + 8]), track = *reinterpret_cast<uint32_t*>(&d[r + 0x24]);
                    if (hash != job.lineHash[0] && hash != job.lineHash[1]) continue;
                    for (int i = 0; i < job.count; ++i)
                        if (job.ids[i] == track)
                            raw.push_back({*reinterpret_cast<float*>(&d[r + 0x10]), *reinterpret_cast<float*>(&d[r + 0x14]),
                                           *reinterpret_cast<uint16_t*>(&d[r + 0x20]), i});
                }
            o += 8 + size;
        }
    int w = 0, used = 0, zoned = 0;
    for (int i = 0; i < job.count; ++i) {        // the largest map's size
        sprintf_s(path, "TRACKS\\TRACKMAP%d.BIN", job.ids[i]);
        if (VenueReadFile(path, d)) w = (std::max)(w, TrackMapWidth(d));
    }
    std::vector<uint32_t> orig, st, hi, lo, divMin;
    if (w) {
        float f = w / 2048.0f * job.venue->tick;
        std::vector<VenueMark> marks;
        for (auto& r : raw) {
            VenueMark m{r.layout};
            m.px = (r.x - job.frame[0]) / job.frame[2] * w, m.py = (job.frame[1] - r.y) / job.frame[2] * w;
            float a = r.heading * 6.2831853f / 65536.0f + 1.5707963f;   // a start line's heading runs along the line
            m.ca = cosf(a), m.sa = sinf(a);
            int border = static_cast<int>(150 * f) + 4;
            m.x0 = (std::max)(0, static_cast<int>(m.px) - border), m.y0 = (std::max)(0, static_cast<int>(m.py) - border);
            m.ww = (std::min)(w, static_cast<int>(m.px) + border) - m.x0, m.hh = (std::min)(w, static_cast<int>(m.py) + border) - m.y0;
            if (m.ww > 0 && m.hh > 0) marks.push_back(std::move(m));
        }
        int native[VENUE_MAX_LAYOUTS] = {};
        for (auto& m : marks) m.crops.assign(static_cast<size_t>(job.count) * m.ww * m.hh, 0);
        for (int j = 0; j < job.count; ++j) {    // pass 1: every layout's pixels around every mark
            if (!(native[j] = DecodeTrackMap(job.ids[j], w, orig))) continue;
            for (auto& m : marks)
                for (int y = 0; y < m.hh; ++y)
                    memcpy(&m.crops[(static_cast<size_t>(j) * m.hh + y) * m.ww], &orig[static_cast<size_t>(m.y0 + y) * w + m.x0],
                           m.ww * 4);
        }
        size_t n = static_cast<size_t>(w) * w;
        std::vector<uint8_t> tz(n), a(n), b(n), dist(n), hasDiv(n), allB(n, 1);
        divMin.assign(n, 0xFFFFFFFF), hi.assign(n, 0), lo.assign(n, 0xFFFFFFFF);
        for (int i = 0; i < job.count; ++i) {    // pass 2: one layout at a time
            if (!native[i] || !DecodeTrackMap(job.ids[i], w, orig)) continue;
            st = orig;
            std::fill(tz.begin(), tz.end(), 0);
            for (auto& m : marks)
                if (m.layout == i) zoned += EraseStartMark(st, tz, w, f, job.count, m);
            // Dividers: dark lines inside this layout's own white road, away from its marks.
            int k = (std::max)(1, static_cast<int>(lroundf(3.0f * w / native[i])));
            for (size_t p = 0; p < n; ++p) a[p] = Luma(orig[p]) > 600;
            SquareFilter(a.data(), b.data(), w, k, true);
            SquareFilter(b.data(), dist.data(), w, k, false);   // closing of the white
            for (size_t p = 0; p < n; ++p) b[p] = dist[p] && !a[p] && Luma(orig[p]) < 150;
            DistanceL1(tz.data(), dist.data(), w, w);
            for (size_t p = 0; p < n; ++p) b[p] = b[p] && dist[p] > k;
            DistanceL1(b.data(), dist.data(), w, w);             // dist <= k: near a divider
            for (size_t p = 0; p < n; ++p) {
                if (b[p]) {
                    hasDiv[p] = 1;
                    uint32_t x = divMin[p], y = orig[p], c = 0;
                    for (int ch = 0; ch < 24; ch += 8) c |= (std::min)(x >> ch & 255, y >> ch & 255) << ch;
                    divMin[p] = c;
                }
                int l = Luma(st[p]);
                if (l > 600 && dist[p] > k) allB[p] = 0;          // white here without a divider of its own close by
                if (l > Luma(hi[p])) hi[p] = st[p];
                if (l < Luma(lo[p])) lo[p] = st[p];
            }
            ++used;
        }
        if (used) {
            orig.clear(), orig.shrink_to_fit(), st.clear(), st.shrink_to_fit();
            for (size_t p = 0; p < n; ++p) {     // the routes' white over the darkest of the rest, by the white's brightness
                uint32_t W = hi[p], D = lo[p], c = 0xFF000000;
                float t = (std::min)(1.0f, (std::max)(0.0f, (Luma(W) - 300) / 260.0f));
                for (int ch = 0; ch < 24; ch += 8) {
                    uint32_t v = static_cast<uint32_t>((D >> ch & 255) * (1 - t) + (W >> ch & 255) * t);
                    if (hasDiv[p] && allB[p]) v = (std::min)(v, divMin[p] >> ch & 255);
                    c |= v << ch;
                }
                hi[p] = c;
            }
        }
    }
    g_vmPixels.swap(hi);
    g_vmWidth = used ? w : 0;
    g_vmBuilt = job.venue;
    sprintf_s(g_vmReport, "venue minimap: %s, %d of %d layout maps at %d px, %d start marks (%d px replaced), %lu ms",
              job.venue->name, used, job.count, w, static_cast<int>(raw.size()), zoned, GetTickCount() - t0);
    InterlockedExchange(&g_vmReportReady, 1);
    InterlockedExchange(&g_vmBusy, 0);
    return 0;
}


// StartSpots, while the cars are placed: build the venue's map unless it is built already or being built.
static void VenueMinimapPrepare(const FreeRunStart& venue) {
    if (g_vmBusy || g_vmBuilt == &venue) return;
    VenueJob job{};
    job.venue = &venue;
    for (const uint16_t* id = venue.layouts; *id && job.count < VENUE_MAX_LAYOUTS; ++id) job.ids[job.count++] = *id;
    auto record = reinterpret_cast<uint8_t*(__cdecl*)(int)>(FN_TRACK_RECORD);
    const uint8_t* first = record(job.ids[0]);
    if (!job.count || !first) { Log("venue minimap: %s: no track record", venue.name); return; }
    memcpy(job.frame, first + TRACK_MAP_LEFT, sizeof(job.frame));
    strncpy_s(job.region, reinterpret_cast<const char*>(first + TRACK_REGION), _TRUNCATE);
    auto hash = reinterpret_cast<uint32_t(__cdecl*)(const char*)>(FN_STRING_HASH);
    job.lineHash[0] = hash("ForwardStartLine");
    job.lineHash[1] = hash("BackwardStartLine");
    g_vmJob = job;
    g_vmBuilt = nullptr;
    InterlockedExchange(&g_vmBusy, 1);
    if (HANDLE h = CreateThread(nullptr, 0, VenueMinimapThread, nullptr, 0, nullptr)) CloseHandle(h);
    else { InterlockedExchange(&g_vmBusy, 0); Log("venue minimap: no thread"); }
}

static IDirect3DTexture9* CreateVenueTexture(IDirect3DDevice9* device) {
    int w = g_vmWidth;
    IDirect3DTexture9* tex = nullptr;
    if (FAILED(device->CreateTexture(w, w, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr))) return nullptr;
    std::vector<uint32_t> level(g_vmPixels), half;
    for (DWORD l = 0; l < tex->GetLevelCount(); ++l) {
        D3DLOCKED_RECT lock;
        if (FAILED(tex->LockRect(l, &lock, nullptr, 0))) { tex->Release(); return nullptr; }
        for (int y = 0; y < w; ++y) memcpy(static_cast<uint8_t*>(lock.pBits) + y * lock.Pitch, &level[y * w], w * 4);
        tex->UnlockRect(l);
        if (w == 1) break;
        int h = w / 2;                           // next level: 2x2 average
        half.assign(static_cast<size_t>(h) * h, 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < h; ++x) {
                const uint32_t* s = &level[static_cast<size_t>(2 * y) * w + 2 * x];
                uint32_t c = 0;
                for (int ch = 0; ch < 32; ch += 8)
                    c |= (((s[0] >> ch & 255) + (s[1] >> ch & 255) + (s[w] >> ch & 255) + (s[w + 1] >> ch & 255) + 2) / 4) << ch;
                half[static_cast<size_t>(y) * h + x] = c;
            }
        level.swap(half);
        w = h;
    }
    return tex;
}

// Each minimap update: in a venue's Free Run, its map and frame once built; elsewhere the game's own record.
static void VenueMinimap(uint8_t* mgr) {
    auto& cached = *reinterpret_cast<uint8_t**>(mgr + MM_TRACK_RECORD);
    const FreeRunStart* venue = g_freeRunPick >= 0 && SplitMode() && at<int>(QR_RACE_TYPE) == RACE_TYPE_FREE_RUN &&
                                at<int>(CURRENT_TRACK) == kFreeRunStarts[g_freeRunPick].track
                                ? &kFreeRunStarts[g_freeRunPick] : nullptr;
    if (venue && !venue->layouts) venue = nullptr;
    if (!g_vmBusy && InterlockedExchange(&g_vmReportReady, 0)) Log("%s", g_vmReport);
    if (!venue) {
        if (cached == g_vmRecord) cached = nullptr;            // the game looks its record up again
        g_vmTextureFor = nullptr;
        if (!g_vmBusy && !g_vmPixels.empty()) { std::vector<uint32_t>().swap(g_vmPixels); g_vmBuilt = nullptr; }
        return;
    }
    if (g_vmBusy || g_vmBuilt != venue) { VenueMinimapPrepare(*venue); return; }
    if (!g_vmWidth) return;                                    // no layout map read: the base map stays
    char name[32];
    sprintf_s(name, "TRACKMAP%d", venue->track);
    uint8_t* info = FindMenuTexture(reinterpret_cast<uint32_t(__cdecl*)(const char*)>(FN_STRING_HASH)(name));
    if (!info) return;
    auto*& slot = *reinterpret_cast<IDirect3DTexture9**>(*reinterpret_cast<uint8_t**>(info + TEXINFO_PLAT) + 0x18);
    if (!slot) return;
    if (slot != g_vmTexture || g_vmTextureFor != venue) {
        IDirect3DDevice9* device = nullptr;
        if (FAILED(slot->GetDevice(&device))) return;
        IDirect3DTexture9* tex = CreateVenueTexture(device);
        device->Release();
        if (!tex) { Log("venue minimap: texture failed"); g_vmWidth = 0; return; }
        slot->Release();
        slot = g_vmTexture = tex;
        g_vmTextureFor = venue;
        const uint8_t* base = reinterpret_cast<uint8_t*(__cdecl*)(int)>(FN_TRACK_RECORD)(venue->track);
        const uint8_t* layout = reinterpret_cast<uint8_t*(__cdecl*)(int)>(FN_TRACK_RECORD)(venue->layouts[0]);
        memcpy(g_vmRecord, base, TRACK_RECORD_SIZE);
        memcpy(g_vmRecord + TRACK_MAP_LEFT, layout + TRACK_MAP_LEFT, 12);
        memcpy(g_vmRecord + TRACK_MAP_ZOOM, layout + TRACK_MAP_ZOOM, 4);
        Log("venue minimap: %s on %s (%d px)", venue->name, name, g_vmWidth);
    }
    cached = g_vmRecord;
}
