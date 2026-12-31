#include "geometry/ModelOps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <unordered_map>

#include "manifold/polygon.h"

namespace geometry::ops
{

using manifold::ivec3;
using manifold::Manifold;
using manifold::MeshGL64;

namespace
{

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kMinStep = 1e-5;  // points nearer than this are one point (m)
constexpr int kHelixStepsPerTurn = 48;
constexpr int kRoundPoints = 64;

double cross(vec2 a, vec2 b)
{
    return a.x * b.y - a.y * b.x;
}
double length(vec2 a)
{
    return std::hypot(a.x, a.y);
}
vec2 unit(vec2 a)
{
    const double l = length(a);
    return l > 0.0 ? a / l : vec2(1.0, 0.0);
}
vec3 crossProduct(vec3 a, vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double dotProduct(vec3 a, vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
double length(vec3 a)
{
    return std::sqrt(dotProduct(a, a));
}
vec3 unit(vec3 a)
{
    const double l = length(a);
    return l > 0.0 ? a / l : vec3(0.0, 1.0, 0.0);
}
vec2 rotated(vec2 p, double radians)
{
    const double c = std::cos(radians);
    const double s = std::sin(radians);
    return {p.x * c - p.y * s, p.x * s + p.y * c};
}
vec3 axisVector(int axis)
{
    return {axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0};
}
// Plan point at a height -> world
vec3 onPlan(vec2 p, double y)
{
    return {p.x, y, -p.y};
}

Result failed(std::string message)
{
    Result r;
    r.error = std::move(message);
    return r;
}

std::string tooDetailed(size_t triangles)
{
    std::string n = std::to_string(triangles);
    for (int i = static_cast<int>(n.size()) - 3; i > 0; i -= 3)
        n.insert(static_cast<size_t>(i), ",");
    return "The result would have " + n + " triangles. The limit is 1,000,000. Use less detail.";
}

// --- Do two triangles of a mesh pass through each other? -----------------------------------------

struct Tri
{
    std::array<vec3, 3> p;
    ivec3 corners;
};

// The edge a-b goes through the triangle. If they share a corner, only a hit well inside counts;
// otherwise a hit on the triangle's border is a crossing too.
bool edgeCrosses(vec3 a, vec3 b, const Tri& t, double eps, bool share)
{
    const vec3 e1 = t.p[1] - t.p[0];
    const vec3 e2 = t.p[2] - t.p[0];
    const vec3 n = crossProduct(e1, e2);
    const double nl = length(n);
    if (nl <= eps * eps)
        return false;
    const double da = dotProduct(n, a - t.p[0]) / nl;
    const double db = dotProduct(n, b - t.p[0]) / nl;
    if (!((da > eps && db < -eps) || (da < -eps && db > eps)))
        return false;
    const vec3 hit = a + (b - a) * (da / (da - db));
    for (int i = 0; i < 3; ++i)
    {
        const vec3 q0 = t.p[static_cast<size_t>(i)];
        const vec3 q1 = t.p[static_cast<size_t>((i + 1) % 3)];
        const double edge = length(q1 - q0);
        if (edge <= eps ||
            dotProduct(crossProduct(q1 - q0, hit - q0), n) / (nl * edge) <= (share ? eps : -eps))
            return false;
    }
    return true;
}

class CrossingTest
{
   public:
    CrossingTest(const std::vector<vec3>& points, const std::vector<ivec3>& triangles,
                 const Context& ctx)
        : m_ctx(ctx)
    {
        vec3 lo(std::numeric_limits<double>::max());
        vec3 hi(std::numeric_limits<double>::lowest());
        m_items.reserve(triangles.size());
        for (const ivec3& t : triangles)
        {
            Item item;
            item.tri.corners = t;
            for (int i = 0; i < 3; ++i)
            {
                const vec3 p = points[static_cast<size_t>(t[i])];
                item.tri.p[static_cast<size_t>(i)] = p;
                for (int a = 0; a < 3; ++a)
                {
                    item.lo[a] = i == 0 ? p[a] : std::min(item.lo[a], p[a]);
                    item.hi[a] = i == 0 ? p[a] : std::max(item.hi[a], p[a]);
                }
            }
            for (int a = 0; a < 3; ++a)
            {
                lo[a] = std::min(lo[a], item.lo[a]);
                hi[a] = std::max(hi[a], item.hi[a]);
            }
            m_items.push_back(item);
        }
        m_eps = length(hi - lo) * 1e-7;
        if (!m_items.empty())
            build(0, m_items.size());
    }

    bool any() { return !m_nodes.empty() && inside(0); }

   private:
    struct Item
    {
        Tri tri;
        vec3 lo;
        vec3 hi;
    };
    struct Node
    {
        vec3 lo;
        vec3 hi;
        size_t begin;
        size_t end;
        size_t left{0};  // 0: a leaf
        size_t right{0};
    };
    static constexpr size_t kLeaf = 4;

    size_t build(size_t begin, size_t end)
    {
        Node node{m_items[begin].lo, m_items[begin].hi, begin, end};
        for (size_t i = begin; i < end; ++i)
            for (int a = 0; a < 3; ++a)
            {
                node.lo[a] = std::min(node.lo[a], m_items[i].lo[a]);
                node.hi[a] = std::max(node.hi[a], m_items[i].hi[a]);
            }
        const size_t index = m_nodes.size();
        m_nodes.push_back(node);
        if (end - begin <= kLeaf)
            return index;
        const vec3 size = node.hi - node.lo;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const size_t mid = (begin + end) / 2;
        const auto at = [this](size_t i) { return m_items.begin() + static_cast<long>(i); };
        std::nth_element(at(begin), at(mid), at(end), [axis](const Item& a, const Item& b)
                         { return a.lo[axis] + a.hi[axis] < b.lo[axis] + b.hi[axis]; });
        const size_t left = build(begin, mid);
        const size_t right = build(mid, end);
        m_nodes[index].left = left;
        m_nodes[index].right = right;
        return index;
    }

    // Boxes that only touch can't contain a crossing
    template <typename A, typename B>
    bool apart(const A& a, const B& b) const
    {
        for (int i = 0; i < 3; ++i)
            if (a.lo[i] > b.hi[i] - m_eps * 0.5 || b.lo[i] > a.hi[i] - m_eps * 0.5)
            {
                // Flat boxes (an axis-aligned triangle) have no depth to compare
                if (a.lo[i] > b.hi[i] || b.lo[i] > a.hi[i])
                    return true;
            }
        return false;
    }

    bool cross(const Item& a, const Item& b) const
    {
        if (apart(a, b))
            return false;
        const auto has = [](const Tri& t, int v)
        { return t.corners[0] == v || t.corners[1] == v || t.corners[2] == v; };
        // An edge that ends in a corner of the other triangle only touches it there
        const auto crosses = [&](const Tri& s, const Tri& t)
        {
            for (int i = 0; i < 3; ++i)
            {
                const int j = (i + 1) % 3;
                const bool share = has(t, s.corners[i]) || has(t, s.corners[j]);
                if (edgeCrosses(s.p[static_cast<size_t>(i)], s.p[static_cast<size_t>(j)], t, m_eps,
                                share))
                    return true;
            }
            return false;
        };
        if (crosses(a.tri, b.tri) || crosses(b.tri, a.tri))
            return true;
        return false;
    }

    bool inside(size_t n)
    {
        if (m_ctx.Cancelled())
            return false;
        const Node node = m_nodes[n];
        if (node.left == 0)
        {
            for (size_t i = node.begin; i < node.end; ++i)
                for (size_t j = i + 1; j < node.end; ++j)
                    if (cross(m_items[i], m_items[j]))
                        return true;
            return false;
        }
        return inside(node.left) || inside(node.right) || between(node.left, node.right);
    }

    bool between(size_t n, size_t m)
    {
        const Node& a = m_nodes[n];
        const Node& b = m_nodes[m];
        if (apart(a, b))
            return false;
        if (a.left == 0 && b.left == 0)
        {
            for (size_t i = a.begin; i < a.end; ++i)
                for (size_t j = b.begin; j < b.end; ++j)
                    if (cross(m_items[i], m_items[j]))
                        return true;
            return false;
        }
        const bool splitA = b.left == 0 || (a.left != 0 && a.end - a.begin >= b.end - b.begin);
        if (splitA)
            return between(a.left, m) || between(a.right, m);
        return between(n, b.left) || between(n, b.right);
    }

    const Context& m_ctx;
    std::vector<Item> m_items;
    std::vector<Node> m_nodes;
    double m_eps{0.0};
};

// --- Rings joined into a solid -------------------------------------------------------------------

struct Skin
{
    std::vector<std::vector<vec3>> rings;  // equal sizes, counter-clockwise seen from the end
    bool closed{false};                    // the last ring joins the first one
    bool pointed{false};                   // all of the last ring is one point
    Outline startCap;                      // 2D shapes used to fill the two ends
    Outline endCap;
};

Result buildSkin(const Skin& s, const char* crossingMessage, const Context& ctx)
{
    const size_t n = s.rings.front().size();
    const size_t ringCount = s.rings.size();
    const size_t bands = s.closed ? ringCount : ringCount - 1;
    const size_t estimate = 2 * n * (bands + 1);
    if (estimate > kMaxTriangles)
        return failed(tooDetailed(estimate));

    std::vector<vec3> points;
    points.reserve(n * ringCount);
    for (size_t r = 0; r < ringCount; ++r)
    {
        if (s.pointed && r + 1 == ringCount)
            points.push_back(s.rings[r].front());
        else
            points.insert(points.end(), s.rings[r].begin(), s.rings[r].end());
    }

    std::vector<ivec3> end;
    std::vector<ivec3> start;
    std::vector<ivec3> sides;
    sides.reserve(2 * n * bands);
    for (size_t r = 0; r < bands; ++r)
    {
        const int a = static_cast<int>(r * n);
        const int b = static_cast<int>(((r + 1) % ringCount) * n);
        const bool toPoint = s.pointed && r + 1 == bands;
        for (size_t k = 0; k < n; ++k)
        {
            const int i = static_cast<int>(k);
            const int j = static_cast<int>((k + 1) % n);
            if (toPoint)
            {
                sides.push_back({a + i, a + j, b});
                continue;
            }
            const auto at = [&points](int v) { return points[static_cast<size_t>(v)]; };
            // The shorter diagonal follows a twisted wall more closely
            if (length(at(a + i) - at(b + j)) <= length(at(a + j) - at(b + i)) * (1.0 + 1e-9))
            {
                sides.push_back({a + i, a + j, b + j});
                sides.push_back({a + i, b + j, b + i});
            }
            else
            {
                sides.push_back({a + i, a + j, b + i});
                sides.push_back({a + j, b + j, b + i});
            }
        }
    }
    if (!s.closed)
    {
        for (const ivec3& t : manifold::Triangulate({s.startCap}))
            start.push_back({t[0], t[2], t[1]});
        if (!s.pointed)
        {
            const int last = static_cast<int>((ringCount - 1) * n);
            for (const ivec3& t : manifold::Triangulate({s.endCap}))
                end.push_back({last + t[0], last + t[1], last + t[2]});
        }
    }
    if (ctx.Cancelled())
    {
        Result r;
        r.cancelled = true;
        return r;
    }

    std::vector<ivec3> all = end;
    all.insert(all.end(), start.begin(), start.end());
    all.insert(all.end(), sides.begin(), sides.end());
    if (CrossingTest(points, all, ctx).any())
        return failed(crossingMessage);

    MeshGL64 mesh;
    mesh.numProp = 3;
    mesh.vertProperties.reserve(points.size() * 3);
    for (const vec3& p : points)
        mesh.vertProperties.insert(mesh.vertProperties.end(), {p.x, p.y, p.z});
    Result result;
    const uint32_t firstId = Manifold::ReserveIDs(3);
    result.faceIds = {firstId, firstId + 1, firstId + 2};
    const std::vector<ivec3>* groups[] = {&end, &start, &sides};
    for (uint32_t g = 0; g < 3; ++g)
    {
        if (groups[g]->empty())
            continue;
        mesh.runIndex.push_back(mesh.triVerts.size());
        mesh.runOriginalID.push_back(firstId + g);
        for (const ivec3& t : *groups[g])
            for (int k = 0; k < 3; ++k)
                mesh.triVerts.push_back(static_cast<uint64_t>(t[k]));
    }
    mesh.runIndex.push_back(mesh.triVerts.size());

    const Solid solid(mesh);
    if (solid.Status() == Manifold::Error::NoError && solid.Volume() <= 0.0)
        return failed(crossingMessage);
    Result checked = finish(solid, ctx, "The shape is too thin to be a solid.");
    checked.faceIds = result.faceIds;
    return checked;
}

const char* const kOutlineCrosses =
    "The outline crosses itself. Move or undo points so that its lines don't cross.";

// Problems of a sketched outline, or nothing
std::string outlineProblem(const Outline& clean)
{
    if (clean.size() < 3 || std::abs(area(clean)) < 1e-9)
        return "The outline needs at least 3 points that aren't on one line.";
    if (crossesItself(clean))
        return kOutlineCrosses;
    return {};
}

int slicesFor(double degrees)
{
    return std::max(1, static_cast<int>(std::ceil(std::abs(degrees) / kMaxTwistPerSlice - 1e-6)));
}

// A twisted wall is curved: long edges get points in between, so that it is smooth and keeps its
// thickness
Outline subdivided(const Outline& o, vec2 centre)
{
    double reach = 0.0;
    for (const vec2& p : o)
        reach = std::max(reach, length(p - centre));
    Outline out;
    for (size_t i = 0; i < o.size(); ++i)
    {
        const vec2 step = o[(i + 1) % o.size()] - o[i];
        const int pieces =
            std::clamp(static_cast<int>(std::ceil(length(step) * 4.0 / reach)), 1, 8);
        for (int k = 0; k < pieces; ++k)
            out.push_back(o[i] + step * (static_cast<double>(k) / pieces));
    }
    return out;
}

Outline ellipse(double width, double depth, int points)
{
    Outline o;
    for (int i = 0; i < points; ++i)
    {
        const double a = 2.0 * kPi * i / points;
        o.push_back({width * 0.5 * std::cos(a), depth * 0.5 * std::sin(a)});
    }
    return o;
}

Outline rectangle(double width, double depth)
{
    const double x = width * 0.5;
    const double y = depth * 0.5;
    return {{x, y}, {-x, y}, {-x, -y}, {x, -y}};
}

// Moves the middle of the outline's bounds to (0, 0)
Outline centred(Outline o)
{
    vec2 lo = o.front();
    vec2 hi = o.front();
    for (const vec2& p : o)
    {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
    }
    for (vec2& p : o)
        p = p - (lo + hi) * 0.5;
    return o;
}

// --- Loft: the same number of points on both outlines --------------------------------------------

// Position along the closed outline, as a fraction 0..1 of its length, for every point
struct Measured
{
    Outline points;
    std::vector<double> at;  // one more than points: ends with 1
    explicit Measured(const Outline& o) : points(o)
    {
        double total = 0.0;
        at.push_back(0.0);
        for (size_t i = 0; i < o.size(); ++i)
        {
            total += length(o[(i + 1) % o.size()] - o[i]);
            at.push_back(total);
        }
        for (double& a : at)
            a /= total;
        at.back() = 1.0;
    }
    vec2 point(double f) const
    {
        f -= std::floor(f);
        const auto it = std::upper_bound(at.begin(), at.end(), f);
        const size_t i = std::min(points.size() - 1,
                                  static_cast<size_t>(std::max<long>(0, it - at.begin() - 1)));
        const double span = at[i + 1] - at[i];
        const double t = span > 0.0 ? (f - at[i]) / span : 0.0;
        const vec2 a = points[i];
        return a + (points[(i + 1) % points.size()] - a) * t;
    }
};

double angleOf(vec2 p)
{
    const double a = std::atan2(p.y, p.x);
    return a < 0.0 ? a + 2.0 * kPi : a;
}

std::vector<size_t> sharpCorners(const Outline& o)
{
    std::vector<size_t> corners;
    for (size_t i = 0; i < o.size(); ++i)
    {
        const vec2 in = unit(o[i] - o[(i + o.size() - 1) % o.size()]);
        const vec2 out = unit(o[(i + 1) % o.size()] - o[i]);
        if (in.x * out.x + in.y * out.y < std::cos(20.0 * kDegToRad))
            corners.push_back(i);
    }
    return corners;
}

// Every direction from (0, 0) meets the outline once, so points can be matched by direction
bool seenFromCentre(const Outline& o)
{
    for (size_t i = 0; i < o.size(); ++i)
    {
        const vec2 a = o[i];
        const vec2 b = o[(i + 1) % o.size()];
        if (cross(a, b) <= 1e-6 * length(a) * length(b))
            return false;
    }
    return true;
}

vec2 pointInDirection(const Outline& o, double angle)
{
    const vec2 d(std::cos(angle), std::sin(angle));
    vec2 best = o.front();
    double bestMiss = std::numeric_limits<double>::max();
    for (size_t i = 0; i < o.size(); ++i)
    {
        const vec2 a = o[i];
        const vec2 e = o[(i + 1) % o.size()] - a;
        const double denominator = cross(d, e);
        if (std::abs(denominator) < 1e-15)
            continue;
        const double along = cross(a, e) / denominator;  // distance from the centre
        const double t = cross(a, d) / denominator;      // position on the edge
        const double miss = std::max({0.0, -t, t - 1.0});
        if (along > 0.0 && miss < bestMiss)
        {
            bestMiss = miss;
            best = a + e * std::clamp(t, 0.0, 1.0);
        }
    }
    return best;
}

void sortedUnique(std::vector<double>& v, double step)
{
    std::sort(v.begin(), v.end());
    std::vector<double> kept;
    for (double x : v)
        if (kept.empty() || x - kept.back() > step)
            kept.push_back(x);
    v = std::move(kept);
}

// a and b get the same number of points; point i of one belongs to point i of the other
void matchOutlines(const Outline& a, const Outline& b, Outline& outA, Outline& outB)
{
    const std::vector<size_t> ca = sharpCorners(a);
    const std::vector<size_t> cb = sharpCorners(b);
    if (!ca.empty() && ca.size() == cb.size())
    {
        // Corner to corner, turned so that the directions agree best
        const size_t n = ca.size();
        size_t bestShift = 0;
        double best = std::numeric_limits<double>::max();
        for (size_t shift = 0; shift < n; ++shift)
        {
            double sum = 0.0;
            for (size_t i = 0; i < n; ++i)
            {
                const double d =
                    std::remainder(angleOf(b[cb[(i + shift) % n]]) - angleOf(a[ca[i]]), 2.0 * kPi);
                sum += d * d;
            }
            if (sum < best - 1e-9)
            {
                best = sum;
                bestShift = shift;
            }
        }
        const Measured ma(a);
        const Measured mb(b);
        for (size_t i = 0; i < n; ++i)
        {
            const auto span = [n](const Measured& m, const std::vector<size_t>& c, size_t k)
            {
                const double from = m.at[c[k]];
                double to = m.at[c[(k + 1) % n]];
                if (to <= from)
                    to += 1.0;
                return std::pair{from, to};
            };
            const auto [a0, a1] = span(ma, ca, i);
            const auto [b0, b1] = span(mb, cb, (i + bestShift) % n);
            std::vector<double> stops = {0.0};
            const auto addStops = [&stops](const Measured& m, double from, double to)
            {
                for (size_t k = 0; k < m.points.size(); ++k)
                    for (double f : {m.at[k], m.at[k] + 1.0})
                        if (f > from && f < to)
                            stops.push_back((f - from) / (to - from));
            };
            addStops(ma, a0, a1);
            addStops(mb, b0, b1);
            sortedUnique(stops, 1e-6);
            for (double t : stops)
            {
                if (t > 1.0 - 1e-6)
                    continue;
                outA.push_back(ma.point(a0 + (a1 - a0) * t));
                outB.push_back(mb.point(b0 + (b1 - b0) * t));
            }
        }
        return;
    }

    const bool byDirection = seenFromCentre(a) && seenFromCentre(b);
    const Measured ma(a);
    const Measured mb(b);
    // By length along the outline, from the start that keeps matching points closest together, so
    // that the sides don't twist
    const double sa = 0.0;
    double sb = 0.0;
    if (!byDirection)
    {
        constexpr int kSamples = 96;
        double reachA = 0.0;
        double reachB = 0.0;
        for (const vec2& p : a)
            reachA = std::max(reachA, length(p));
        for (const vec2& p : b)
            reachB = std::max(reachB, length(p));
        double best = std::numeric_limits<double>::max();
        for (int shift = 0; shift < kSamples; ++shift)
        {
            double sum = 0.0;
            for (int i = 0; i < kSamples; ++i)
            {
                const vec2 d = ma.point(static_cast<double>(i) / kSamples) / reachA -
                               mb.point(static_cast<double>(i + shift) / kSamples) / reachB;
                sum += d.x * d.x + d.y * d.y;
            }
            if (sum < best)
            {
                best = sum;
                sb = static_cast<double>(shift) / kSamples;
            }
        }
    }
    std::vector<double> stops;
    const auto addStops = [&](const Measured& m, double start)
    {
        for (size_t i = 0; i < m.points.size(); ++i)
        {
            double f = byDirection ? angleOf(m.points[i]) / (2.0 * kPi) : m.at[i] - start;
            stops.push_back(f - std::floor(f));
        }
    };
    addStops(ma, sa);
    addStops(mb, sb);
    sortedUnique(stops, 1e-5);
    if (stops.size() > 1 && stops.back() - stops.front() > 1.0 - 1e-5)
        stops.pop_back();
    for (double t : stops)
    {
        outA.push_back(byDirection ? pointInDirection(a, t * 2.0 * kPi) : ma.point(sa + t));
        outB.push_back(byDirection ? pointInDirection(b, t * 2.0 * kPi) : mb.point(sb + t));
    }
}

// Y up in the scene, Z up for Manifold's Slice and Extrude
Solid toZUp(const Solid& s)
{
    return s.Rotate(90.0, 0.0, 0.0);
}
Solid toYUp(const Solid& s)
{
    return s.Rotate(-90.0, 0.0, 0.0);
}

bool cancelledStatus(Manifold::Error status)
{
    return status == Manifold::Error::Cancelled;
}

}  // namespace

void clampShapeParams(ShapeParams& p)
{
    const ShapeParams d;
    const auto fix = [](float& v, float lo, float hi, float fallback)
    { v = std::isfinite(v) ? std::clamp(v, lo, hi) : fallback; };
    fix(p.twistDeg, -3600.0f, 3600.0f, d.twistDeg);
    fix(p.topScale, 0.0f, 3.0f, d.topScale);
    p.turnAboutOrigin = p.turnAboutOrigin != 0;
    p.sweepProfile = std::clamp(p.sweepProfile, 0, 3);
    fix(p.profileWidth, 0.001f, 50.0f, d.profileWidth);
    fix(p.profileHeight, 0.001f, 50.0f, d.profileHeight);
    fix(p.profileScale, 0.001f, 100.0f, d.profileScale);
    p.sweepPath = std::clamp(p.sweepPath, 0, 1);
    p.pathClosed = p.pathClosed != 0;
    p.pathSmooth = p.pathSmooth != 0;
    fix(p.pathRise, -50.0f, 50.0f, d.pathRise);
    fix(p.helixRadius, 0.001f, 50.0f, d.helixRadius);
    fix(p.helixPitch, 0.0f, 50.0f, d.helixPitch);
    fix(p.helixTurns, 0.1f, 200.0f, d.helixTurns);
    p.helixLeft = p.helixLeft != 0;
    p.bottomShape = std::clamp(p.bottomShape, 0, 3);
    p.topShape = std::clamp(p.topShape, 0, 3);
    fix(p.bottomWidth, 0.01f, 50.0f, d.bottomWidth);
    fix(p.bottomDepth, 0.01f, 50.0f, d.bottomDepth);
    fix(p.topWidth, 0.01f, 50.0f, d.topWidth);
    fix(p.topDepth, 0.01f, 50.0f, d.topDepth);
    fix(p.topShiftX, -50.0f, 50.0f, d.topShiftX);
    fix(p.topShiftZ, -50.0f, 50.0f, d.topShiftZ);
    fix(p.topTurn, -360.0f, 360.0f, d.topTurn);
}

double area(const Outline& o)
{
    double sum = 0.0;
    for (size_t i = 0; i < o.size(); ++i)
        sum += cross(o[i] - o[0], o[(i + 1) % o.size()] - o[0]);
    return sum * 0.5;
}

vec2 centroid(const Outline& o)
{
    vec2 sum(0.0, 0.0);
    double total = 0.0;
    for (size_t i = 0; i < o.size(); ++i)
    {
        const vec2 a = o[i] - o[0];
        const vec2 b = o[(i + 1) % o.size()] - o[0];
        const double c = cross(a, b);
        sum = sum + (a + b) * c;
        total += c;
    }
    return total == 0.0 ? o[0] : o[0] + sum / (3.0 * total);
}

Outline cleanOutline(const Outline& outline)
{
    Outline clean;
    for (const vec2& p : outline)
        if (std::isfinite(p.x) && std::isfinite(p.y) &&
            (clean.empty() || length(p - clean.back()) > kMinStep))
            clean.push_back(p);
    while (clean.size() > 1 && length(clean.back() - clean.front()) <= kMinStep)
        clean.pop_back();
    if (clean.size() >= 3 && area(clean) < 0.0)
        std::reverse(clean.begin(), clean.end());
    return clean;
}

bool crossesItself(const Outline& o)
{
    const size_t n = o.size();
    if (n < 4)
        return false;
    vec2 lo = o[0];
    vec2 hi = o[0];
    for (const vec2& p : o)
    {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
    }
    const double eps = length(hi - lo) * 1e-9;

    // Edges sorted by their left end: only those that overlap in x are compared
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), size_t{0});
    const auto left = [&o, n](size_t i) { return std::min(o[i].x, o[(i + 1) % n].x); };
    const auto right = [&o, n](size_t i) { return std::max(o[i].x, o[(i + 1) % n].x); };
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return left(a) < left(b); });
    const auto side = [eps](vec2 a, vec2 b, vec2 p)
    {
        const double d = cross(b - a, p - a) / std::max(length(b - a), 1e-300);
        return d > eps ? 1 : d < -eps ? -1 : 0;
    };
    const auto onEdge = [eps](vec2 a, vec2 b, vec2 p)
    {
        return p.x >= std::min(a.x, b.x) - eps && p.x <= std::max(a.x, b.x) + eps &&
               p.y >= std::min(a.y, b.y) - eps && p.y <= std::max(a.y, b.y) + eps;
    };
    for (size_t s = 0; s < n; ++s)
    {
        const size_t i = order[s];
        const vec2 a = o[i];
        const vec2 b = o[(i + 1) % n];
        for (size_t t = s + 1; t < n && left(order[t]) <= right(i) + eps; ++t)
        {
            const size_t j = order[t];
            const vec2 c = o[j];
            const vec2 d = o[(j + 1) % n];
            if (j == (i + 1) % n || i == (j + 1) % n)
            {
                // Neighbours share a point; they overlap only if the outline turns straight back
                const vec2 shared = j == (i + 1) % n ? b : a;
                const vec2 p = j == (i + 1) % n ? a : b;
                const vec2 q = j == (i + 1) % n ? d : c;
                const vec2 u = unit(p - shared);
                const vec2 v = unit(q - shared);
                if (std::abs(cross(u, v)) < 1e-9 && u.x * v.x + u.y * v.y > 0.0)
                    return true;
                continue;
            }
            const int s1 = side(a, b, c);
            const int s2 = side(a, b, d);
            const int s3 = side(c, d, a);
            const int s4 = side(c, d, b);
            if (s1 * s2 < 0 && s3 * s4 < 0)
                return true;
            if ((s1 == 0 && onEdge(a, b, c)) || (s2 == 0 && onEdge(a, b, d)) ||
                (s3 == 0 && onEdge(c, d, a)) || (s4 == 0 && onEdge(c, d, b)))
                return true;
        }
    }
    return false;
}

Outline smoothPath(const Outline& points, bool closed, int steps)
{
    const long n = static_cast<long>(points.size());
    if (n < 3)
        return points;
    const auto at = [&](long i)
    {
        if (closed)
            return points[static_cast<size_t>((i % n + n) % n)];
        if (i < 0)
            return points[0] * 2.0 - points[1];
        if (i >= n)
            return points[static_cast<size_t>(n - 1)] * 2.0 - points[static_cast<size_t>(n - 2)];
        return points[static_cast<size_t>(i)];
    };
    Outline out;
    const long spans = closed ? n : n - 1;
    for (long i = 0; i < spans; ++i)
    {
        const vec2 p0 = at(i - 1);
        const vec2 p1 = at(i);
        const vec2 p2 = at(i + 1);
        const vec2 p3 = at(i + 2);
        for (int s = 0; s < steps; ++s)
        {
            const double t = static_cast<double>(s) / steps;
            const double t2 = t * t;
            const double t3 = t2 * t;
            out.push_back((p1 * 2.0 + (p2 - p0) * t + (p0 * 2.0 - p1 * 5.0 + p2 * 4.0 - p3) * t2 +
                           (p1 * 3.0 - p0 - p2 * 3.0 + p3) * t3) *
                          0.5);
        }
    }
    if (!closed)
        out.push_back(points.back());
    return out;
}

size_t estimateExtrude(size_t points, const ShapeParams& p)
{
    const size_t around = p.twistDeg != 0.0f ? points + 16 : points;  // see subdivided()
    return 2 * around * (static_cast<size_t>(slicesFor(p.twistDeg)) + 1);
}

Result extrude(const Outline& sketch, double height, const ShapeParams& params, const Context& ctx)
{
    ShapeParams p = params;
    clampShapeParams(p);
    Outline outline = cleanOutline(sketch);
    if (std::string problem = outlineProblem(outline); !problem.empty())
        return failed(problem);
    if (!(height > 0.0))
        return failed("The height must be more than 0.");

    const vec2 centre = p.turnAboutOrigin ? vec2(0.0, 0.0) : centroid(outline);
    const int slices = slicesFor(p.twistDeg);
    if (p.twistDeg != 0.0f)
        outline = subdivided(outline, centre);
    if (const size_t n = 2 * outline.size() * (static_cast<size_t>(slices) + 1); n > kMaxTriangles)
        return failed(tooDetailed(n));

    Skin skin;
    skin.pointed = p.topScale < 1e-4f;
    skin.startCap = outline;
    for (int s = 0; s <= slices; ++s)
    {
        const double t = static_cast<double>(s) / slices;
        const double scale = 1.0 + (p.topScale - 1.0) * t;
        const double turn = p.twistDeg * kDegToRad * t;
        std::vector<vec3> ring;
        ring.reserve(outline.size());
        for (const vec2& q : outline)
        {
            const vec2 moved = centre + rotated((q - centre) * scale, turn);
            ring.push_back(onPlan(moved, height * t));
            if (s == slices)
                skin.endCap.push_back(moved);
        }
        if (skin.pointed && s == slices)
            ring.assign(outline.size(), onPlan(centre, height));
        skin.rings.push_back(std::move(ring));
    }
    return buildSkin(skin, "This twist folds the shape into itself. Use less twist.", ctx);
}

size_t estimateSweep(size_t pathPoints, size_t profilePoints, const ShapeParams& p)
{
    const size_t across = p.sweepProfile == static_cast<int>(SweepProfile::Circle)      ? 32
                          : p.sweepProfile == static_cast<int>(SweepProfile::Rectangle) ? 4
                          : p.sweepProfile == static_cast<int>(SweepProfile::Triangle)
                              ? 3
                              : profilePoints;
    const size_t along =
        p.sweepPath == static_cast<int>(SweepPath::Helix)
            ? static_cast<size_t>(std::max(0.0f, p.helixTurns) * kHelixStepsPerTurn) + 2
            : pathPoints * (p.pathSmooth ? 12 : 1) + 1;
    return 2 * across * along;
}

Result sweep(const Outline& path, const Outline& profileSketch, const ShapeParams& params,
             const Context& ctx)
{
    ShapeParams p = params;
    clampShapeParams(p);

    // The profile: x across the path, y up (on a helix: away from the axis)
    Outline profile;
    switch (static_cast<SweepProfile>(p.sweepProfile))
    {
    case SweepProfile::Circle:
        profile = ellipse(p.profileWidth, p.profileWidth, 32);
        break;
    case SweepProfile::Rectangle:
        profile = rectangle(p.profileWidth, p.profileHeight);
        break;
    case SweepProfile::Triangle:
        profile = {{-p.profileWidth * 0.5, -p.profileHeight * 0.5},
                   {p.profileWidth * 0.5, -p.profileHeight * 0.5},
                   {0.0, p.profileHeight * 0.5}};
        break;
    case SweepProfile::Sketch:
    {
        profile = cleanOutline(profileSketch);
        if (std::string problem = outlineProblem(profile); !problem.empty())
            return failed("Profile: " + problem);
        profile = centred(profile);
        for (vec2& q : profile)
            q = q * static_cast<double>(p.profileScale);
        break;
    }
    }
    if (const size_t n = estimateSweep(path.size(), profile.size(), p); n > kMaxTriangles)
        return failed(tooDetailed(n));

    Skin skin;
    skin.startCap = profile;
    skin.endCap = profile;

    if (p.sweepPath == static_cast<int>(SweepPath::Helix))
    {
        // A round wire keeps its thickness across its own direction. Other profiles lie in a plane
        // through the axis, so that a thread as wide as the height per turn just closes.
        const bool round = p.sweepProfile == static_cast<int>(SweepProfile::Circle);
        const char* const turnsMeet =
            "The turns of the helix run into each other. Make the profile smaller, or the radius "
            "or "
            "the height per turn larger.";
        if (p.helixPitch < 1e-4f && p.helixTurns > 0.999f)
            return failed(turnsMeet);
        const double hand = p.helixLeft ? -1.0 : 1.0;
        const double r = p.helixRadius;
        const double risePerRadian = p.helixPitch / (2.0 * kPi);
        const double steps = static_cast<double>(p.helixTurns) * kHelixStepsPerTurn;
        std::vector<double> stops;
        for (int i = 0; i < steps - 1e-3; ++i)
            stops.push_back(i);
        stops.push_back(steps);
        for (double s : stops)
        {
            const double a = 2.0 * kPi * s / kHelixStepsPerTurn;
            const vec2 plan(std::cos(a * hand), std::sin(a * hand));
            const vec3 out = onPlan(plan, 0.0);
            const vec3 centre = onPlan(plan * r, risePerRadian * a);
            const vec3 along = unit(onPlan(vec2(-plan.y, plan.x) * (r * hand), risePerRadian));
            // Across the wire, turned so that across x out = along (or its side of the axis)
            const vec3 across = round ? crossProduct(out, along) : vec3(0.0, hand, 0.0);
            std::vector<vec3> ring;
            for (const vec2& q : profile)
                ring.push_back(centre + across * q.x + out * q.y);
            skin.rings.push_back(std::move(ring));
        }
        return buildSkin(skin, turnsMeet, ctx);
    }

    // A flat path, optionally climbing by an equal amount per metre
    Outline line;
    for (const vec2& q : path)
        if (std::isfinite(q.x) && std::isfinite(q.y) &&
            (line.empty() || length(q - line.back()) > kMinStep))
            line.push_back(q);
    const bool closed = p.pathClosed != 0;
    while (closed && line.size() > 1 && length(line.back() - line.front()) <= kMinStep)
        line.pop_back();
    if (line.size() < (closed ? 3u : 2u))
        return failed(closed ? "A closed path needs at least 3 points."
                             : "The path needs at least 2 points.");
    if (p.pathSmooth)
        line = smoothPath(line, closed, 12);
    skin.closed = closed;
    const char* const runsIntoItself =
        "The sweep runs into itself. Make the profile smaller, or the bends of the path wider.";

    const size_t n = line.size();
    double total = 0.0;
    for (size_t i = 0; i + 1 < n; ++i)
        total += length(line[i + 1] - line[i]);
    const double climb = closed ? 0.0 : p.pathRise / total;  // per metre of path
    double done = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const bool first = i == 0 && !closed;
        const bool last = i + 1 == n && !closed;
        const vec2 in = first ? vec2(0.0, 0.0) : unit(line[i] - line[(i + n - 1) % n]);
        const vec2 out = last ? vec2(0.0, 0.0) : unit(line[(i + 1) % n] - line[i]);
        const vec2 forward = unit(in + out);
        double mitre = 1.0;
        if (!first && !last)
        {
            const double c = forward.x * in.x + forward.y * in.y;  // cosine of half the turn
            if (length(in + out) < 1e-6 || c < std::cos(82.0 * kDegToRad))
                return failed("The path turns straight back at point " + std::to_string(i + 1) +
                              ". Make that corner wider.");
            mitre = 1.0 / c;
        }
        const vec3 along = unit(onPlan(forward, climb));
        const vec3 across = unit(crossProduct(vec3(0.0, 1.0, 0.0), along));
        const vec3 up = crossProduct(along, across);
        const vec3 centre = onPlan(line[i], climb * done);
        std::vector<vec3> ring;
        for (const vec2& q : profile)
            ring.push_back(centre + across * (q.x * mitre) + up * q.y);
        skin.rings.push_back(std::move(ring));
        if (i + 1 < n)
            done += length(line[i + 1] - line[i]);
    }
    // Inside a tight bend the skin would run backwards
    for (size_t i = 0; i + (closed ? 0 : 1) < n; ++i)
    {
        const vec3 forward = onPlan(line[(i + 1) % n] - line[i], 0.0);
        for (size_t k = 0; k < profile.size(); ++k)
            if (dotProduct(skin.rings[(i + 1) % n][k] - skin.rings[i][k], forward) <= 0.0)
                return failed(runsIntoItself);
    }
    return buildSkin(skin, runsIntoItself, ctx);
}

Result loft(const Outline& bottomSketch, const Outline& topSketch, double height,
            const ShapeParams& params, const Context& ctx)
{
    ShapeParams p = params;
    clampShapeParams(p);
    if (!(height > 0.0))
        return failed("The height must be more than 0.");
    std::string problem;
    const auto shape =
        [&problem](int kind, double width, double depth, const Outline& sketch, const char* which)
    {
        switch (static_cast<LoftShape>(kind))
        {
        case LoftShape::Circle:
            return ellipse(width, width, kRoundPoints);
        case LoftShape::Ellipse:
            return ellipse(width, depth, kRoundPoints);
        case LoftShape::Rectangle:
            return rectangle(width, depth);
        case LoftShape::Sketch:
            break;
        }
        const Outline clean = cleanOutline(sketch);
        if (const std::string e = outlineProblem(clean); !e.empty())
        {
            if (problem.empty())
                problem = std::string(which) + ": " + e;
            return Outline{};
        }
        return centred(clean);
    };
    const Outline bottom =
        shape(p.bottomShape, p.bottomWidth, p.bottomDepth, bottomSketch, "Bottom");
    const Outline top = shape(p.topShape, p.topWidth, p.topDepth, topSketch, "Top");
    if (!problem.empty())
        return failed(problem);

    Outline a;
    Outline b;
    matchOutlines(bottom, top, a, b);

    Skin skin;
    const int slices = slicesFor(p.topTurn);
    for (int s = 0; s <= slices; ++s)
    {
        const double t = static_cast<double>(s) / slices;
        const vec2 shift(p.topShiftX * t, -p.topShiftZ * t);
        std::vector<vec3> ring;
        ring.reserve(a.size());
        for (size_t i = 0; i < a.size(); ++i)
        {
            const vec2 q = shift + rotated(a[i] + (b[i] - a[i]) * t, p.topTurn * kDegToRad * t);
            ring.push_back(onPlan(q, height * t));
            if (s == slices)
                skin.endCap.push_back(q);
        }
        skin.rings.push_back(std::move(ring));
    }
    skin.startCap = a;
    return buildSkin(skin,
                     "These two outlines can't be joined without the sides crossing. Turn the top "
                     "or make the outlines more alike.",
                     ctx);
}

// --- Changing solids
// -------------------------------------------------------------------------------

bool insideScene(const Solid& solid)
{
    const manifold::Box b = solid.BoundingBox();
    for (int a = 0; a < 3; ++a)
        if (b.min[a] < -kSceneLimit - 1e-3 || b.max[a] > kSceneLimit + 1e-3)
            return false;
    return true;
}

Result finish(const Solid& solid, const Context& ctx, const char* emptyMessage)
{
    Result r;
    r.solid = solid.WithContext(ctx);
    const Manifold::Error status = r.solid.Status();
    if (cancelledStatus(status) || ctx.Cancelled())
    {
        r = Result();
        r.cancelled = true;
        return r;
    }
    if (status == Manifold::Error::ResultTooLarge)
        return failed("The result is too large. Use less detail.");
    if (status != Manifold::Error::NoError)
        return failed("This isn't a closed solid, so the tool can't work on it.");
    if (r.solid.IsEmpty())
        return failed(emptyMessage);
    if (r.solid.NumTri() > kMaxTriangles)
        return failed(tooDetailed(r.solid.NumTri()));
    return r;
}

std::vector<Copy> patternCopies(const Pattern& p)
{
    std::vector<Copy> copies;
    if (p.kind == Pattern::Circle)
    {
        const int n = std::max(1, p.circleCount);
        const bool full = std::abs(p.angle) >= 360.0 - 1e-3;
        const double step = full ? p.angle / n : p.angle / std::max(1, n - 1);
        for (int i = 0; i < n; ++i)
            copies.push_back({{0.0, 0.0, 0.0}, step * i, p.axis, p.centre});
        return copies;
    }
    const int rows = p.kind == Pattern::Grid ? std::max(1, p.count2) : 1;
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < std::max(1, p.count); ++i)
            copies.push_back(
                {p.spacing * static_cast<double>(i) + p.spacing2 * static_cast<double>(j),
                 0.0,
                 1,
                 {0.0, 0.0, 0.0}});
    return copies;
}

Solid place(const Solid& solid, const Copy& c)
{
    if (c.turn == 0.0)
        return solid.Translate(c.move);
    const vec3 turn = axisVector(c.axis) * c.turn;
    return solid.Translate(c.centre * -1.0)
        .Rotate(turn.x, turn.y, turn.z)
        .Translate(c.centre + c.move);
}

Result pattern(const Solid& solid, const Pattern& p, const Context& ctx)
{
    const std::vector<Copy> copies = patternCopies(p);
    const size_t triangles = solid.NumTri() * copies.size();
    if (triangles > 2 * kMaxTriangles)  // joining overlapping copies removes some
        return failed(tooDetailed(triangles));
    std::vector<Solid> all;
    all.reserve(copies.size());
    for (const Copy& c : copies)
        all.push_back(place(solid, c));
    return unite(all, ctx);
}

Result unite(const std::vector<Solid>& solids, const Context& ctx)
{
    for (const Solid& s : solids)
        if (Result r = finish(s, ctx, "One of the parts is empty."); !r.ok())
            return r;
    return finish(Manifold::BatchBoolean(solids, manifold::OpType::Add), ctx,
                  "The result is empty.");
}

Result subtract(const Solid& solid, const Solid& cutter, const Context& ctx)
{
    return finish(solid - cutter, ctx, "Nothing would be left of the part.");
}

Result mirror(const Solid& solid, int axis, double position, bool join, const Context& ctx)
{
    const vec3 normal = axisVector(axis);
    const Solid image = solid.Mirror(normal).Translate(normal * (2.0 * position));
    if (join)
        return unite({solid, image}, ctx);
    return finish(image, ctx, "The part is empty.");
}

// So that the slowest parts take about 10 s on the phone (Galaxy S23 Ultra). Deeply fluted, twisted
// parts are the slowest for their size: 2,684 triangles took 7.2 s, 3,452 took 9.5 s (10.7 s with a
// 1 cm wall) and 3,964 took 10.6 s. Cancel stopped each within 0.3 s.
size_t hollowLimit()
{
    return 3500;
}

Result hollow(const Solid& part, double thickness, OpenSide open, const Context& ctx)
{
    Result input = finish(part, ctx, "The part is empty.");
    if (!input.ok())
        return input;
    const Solid solid = toZUp(input.solid);
    if (solid.NumTri() > hollowLimit())
        return failed("Hollow works on parts of up to " + std::to_string(hollowLimit()) +
                      " triangles, and this one has " + std::to_string(solid.NumTri()) +
                      ". Hollow it before adding small details.");
    const char* const tooThick = "The wall is too thick: no room is left inside.";

    // The ball's points lie on the axes, so walls square to an axis get exactly this thickness. Its
    // flat faces make other walls a little thinner: 16 segments keep nearly all of them above 95 %,
    // 8 segments left only 84 %.
    const Solid ball = Manifold::Sphere(thickness, 16);
    Result inside = finish(solid.WithContext(ctx).MinkowskiDifference(ball), ctx, tooThick);
    if (!inside.ok())
        return inside;
    Solid cavity = inside.solid;
    if (cavity.Volume() < solid.Volume() * 1e-9)
        return failed(tooThick);

    const manifold::Box outer = solid.BoundingBox();
    const manifold::Box inner = cavity.BoundingBox();
    const double depth = std::min((inner.max.z - inner.min.z) * 0.01, thickness * 0.05);
    std::vector<Solid> cavities = {cavity};
    if (open == OpenSide::Top || open == OpenSide::Both)
    {
        const double from = inner.max.z - depth;
        cavities.push_back(Manifold::Extrude(cavity.Slice(from), outer.max.z - from + thickness)
                               .Translate({0.0, 0.0, from}));
    }
    if (open == OpenSide::Bottom || open == OpenSide::Both)
    {
        const double to = inner.min.z + depth;
        const double from = outer.min.z - thickness;
        cavities.push_back(
            Manifold::Extrude(cavity.Slice(to), to - from).Translate({0.0, 0.0, from}));
    }
    if (cavities.size() > 1)
    {
        Result joined = unite(cavities, ctx);
        if (!joined.ok())
            return joined;
        cavity = joined.solid;
    }
    return subtract(input.solid, toYUp(cavity), ctx);
}

vec3 cutNormal(const Cut& cut)
{
    vec3 n = axisVector(cut.axis);
    const int first = cut.axis == 0 ? 1 : 0;
    const int second = cut.axis == 2 ? 1 : 2;
    const auto turn = [](vec3 v, int axis, double degrees)
    {
        const double c = std::cos(degrees * kDegToRad);
        const double s = std::sin(degrees * kDegToRad);
        const int a = (axis + 1) % 3;
        const int b = (axis + 2) % 3;
        vec3 r = v;
        r[a] = v[a] * c - v[b] * s;
        r[b] = v[a] * s + v[b] * c;
        return r;
    };
    n = turn(n, first, cut.tilt1);
    return turn(n, second, cut.tilt2);
}

SliceResult slice(const Solid& solid, const Cut& cut, const Context& ctx)
{
    SliceResult out;
    Result input = finish(solid, ctx, "The part is empty.");
    if (!input.ok())
    {
        out.above = input;
        out.below = input;
        return out;
    }
    const vec3 n = cutNormal(cut);
    vec3 through = input.solid.BoundingBox().Center();
    through[cut.axis] = cut.position;
    const auto halves = input.solid.SplitByPlane(n, dotProduct(n, through));
    const char* const misses = "The cut doesn't go through the part.";
    out.above = finish(halves.first, ctx, misses);
    out.below = finish(halves.second, ctx, misses);
    return out;
}

// --- Meshes --------------------------------------------------------------------------------------

namespace
{

struct Key3
{
    int64_t x, y, z;
    bool operator==(const Key3&) const = default;
};
struct Key3Hash
{
    size_t operator()(const Key3& k) const
    {
        uint64_t h = static_cast<uint64_t>(k.x) * 0x9E3779B97F4A7C15ull;
        h = (h ^ (h >> 29)) + static_cast<uint64_t>(k.y) * 0xBF58476D1CE4E5B9ull;
        h = (h ^ (h >> 31)) + static_cast<uint64_t>(k.z) * 0x94D049BB133111EBull;
        return static_cast<size_t>(h ^ (h >> 30));
    }
};

Key3 exactKey(const float* p)
{
    uint32_t bits[3];
    for (int a = 0; a < 3; ++a)
    {
        const float v = p[a] == 0.0f ? 0.0f : p[a];  // -0 and 0 are one place
        std::memcpy(&bits[a], &v, sizeof(v));
    }
    return {bits[0], bits[1], bits[2]};
}

// Vertices at exactly the same place become one point; returns the point of every vertex
std::vector<uint32_t> joinPoints(const float* positions, size_t stride, size_t vertexCount,
                                 std::vector<vec3>& points)
{
    std::unordered_map<Key3, uint32_t, Key3Hash> seen;
    seen.reserve(vertexCount);
    std::vector<uint32_t> joined(vertexCount);
    for (size_t i = 0; i < vertexCount; ++i)
    {
        const float* p = positions + i * stride;
        const auto [it, added] =
            seen.try_emplace(exactKey(p), static_cast<uint32_t>(points.size()));
        if (added)
            points.push_back({p[0], p[1], p[2]});
        joined[i] = it->second;
    }
    return joined;
}

// `cell` 0 joins only corners at exactly the same place
Solid weldedSolid(const float* positions, size_t stride, size_t vertexCount,
                  const std::vector<uint32_t>& indices, const std::vector<uint32_t>* runs,
                  const std::vector<MeshRun>* runIds, double cell)
{
    std::unordered_map<Key3, uint32_t, Key3Hash> seen;
    seen.reserve(vertexCount);
    std::vector<uint32_t> remap(vertexCount);
    MeshGL64 mesh;
    mesh.numProp = 3;
    for (size_t i = 0; i < vertexCount; ++i)
    {
        const float* p = positions + i * stride;
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
            return Manifold();
        const auto rounded = [cell](float v)
        { return std::llround(static_cast<double>(v) / cell); };
        const Key3 key =
            cell > 0.0 ? Key3{rounded(p[0]), rounded(p[1]), rounded(p[2])} : exactKey(p);
        const auto [it, added] =
            seen.try_emplace(key, static_cast<uint32_t>(mesh.vertProperties.size() / 3));
        if (added)
            mesh.vertProperties.insert(mesh.vertProperties.end(), {p[0], p[1], p[2]});
        remap[i] = it->second;
    }

    const size_t triangles = indices.size() / 3;
    std::vector<uint32_t> order(triangles);
    std::iota(order.begin(), order.end(), 0u);
    if (runs)
        std::stable_sort(order.begin(), order.end(),
                         [runs](uint32_t a, uint32_t b) { return (*runs)[a] < (*runs)[b]; });
    mesh.triVerts.reserve(indices.size());
    uint32_t current = 0;
    bool any = false;
    for (uint32_t t : order)
    {
        uint32_t v[3];
        for (size_t k = 0; k < 3; ++k)
        {
            const uint32_t i = indices[t * size_t{3} + k];
            if (i >= vertexCount)
                return Manifold();
            v[k] = remap[i];
        }
        if (v[0] == v[1] || v[1] == v[2] || v[2] == v[0])
            continue;
        if (runs && (!any || (*runs)[t] != current))
        {
            current = (*runs)[t];
            mesh.runIndex.push_back(mesh.triVerts.size());
            for (const MeshRun& r : *runIds)
                if (r.value == current)
                    mesh.runOriginalID.push_back(r.id);
        }
        any = true;
        mesh.triVerts.insert(mesh.triVerts.end(), {v[0], v[1], v[2]});
    }
    if (runs)
        mesh.runIndex.push_back(mesh.triVerts.size());

    Solid solid(mesh);
    if (solid.Status() == Manifold::Error::NoError && !solid.IsEmpty() && solid.Volume() < 0.0)
    {
        // Inside out, as in some exported files
        for (size_t i = 0; i + 2 < mesh.triVerts.size(); i += 3)
            std::swap(mesh.triVerts[i + 1], mesh.triVerts[i + 2]);
        solid = Solid(mesh);
    }
    return solid;
}

}  // namespace

Solid solidFromMesh(const float* positions, size_t strideFloats, size_t vertexCount,
                    const std::vector<uint32_t>& indices, const std::vector<uint32_t>* runs,
                    std::vector<MeshRun>* runIds)
{
    if (vertexCount < 4 || indices.size() < 12)
        return Manifold();
    if (runs)
    {
        std::vector<uint32_t> values = *runs;
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
        const uint32_t first = Manifold::ReserveIDs(static_cast<uint32_t>(values.size()));
        runIds->clear();
        for (size_t i = 0; i < values.size(); ++i)
            runIds->push_back({values[i], first + static_cast<uint32_t>(i)});
    }
    double extent = 0.0;
    for (int a = 0; a < 3; ++a)
    {
        float lo = positions[a];
        float hi = lo;
        for (size_t i = 0; i < vertexCount; ++i)
        {
            lo = std::min(lo, positions[i * strideFloats + static_cast<size_t>(a)]);
            hi = std::max(hi, positions[i * strideFloats + static_cast<size_t>(a)]);
        }
        extent = std::max(extent, static_cast<double>(hi) - lo);
    }
    // Corners of an exact mesh match exactly; some files round each triangle on its own
    for (double cell : {0.0, extent * 1e-7, extent * 1e-6, extent * 1e-5, extent * 1e-4})
    {
        Solid s = weldedSolid(positions, strideFloats, vertexCount, indices, runs, runIds, cell);
        if (s.Status() == Manifold::Error::NoError && !s.IsEmpty() &&
            (cell == 0.0 || s.Volume() > extent * extent * extent * 1e-9))
            return s;
    }
    return Manifold();
}

namespace
{

// `corner` holds three joined points per triangle, `id` where each triangle comes from
DrawMesh buildDrawMesh(const std::vector<vec3>& points, const std::vector<uint32_t>& corner,
                       const std::vector<uint32_t>& id, const std::vector<uint32_t>& faceIds)
{
    DrawMesh out;
    const size_t triangles = corner.size() / 3;
    const size_t vertices = points.size();
    if (triangles == 0)
        return out;
    const auto position = [&points](uint32_t v) { return points[v]; };

    // Triangles too thin to have a trustworthy direction take it from a neighbour
    double reach = 0.0;
    for (const vec3& p : points)
        reach = std::max({reach, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    const double thin = reach * 2e-7;
    std::vector<vec3> normal(triangles);
    std::vector<double> weight(triangles);
    std::vector<char> sliver(triangles, 0);
    for (size_t t = 0; t < triangles; ++t)
    {
        const vec3 a = position(corner[t * 3]);
        const vec3 b = position(corner[t * 3 + 1]);
        const vec3 c = position(corner[t * 3 + 2]);
        const vec3 n = crossProduct(b - a, c - a);
        const double l = length(n);
        const double longest = std::max({length(b - a), length(c - b), length(a - c)});
        sliver[t] = !(l > longest * thin);
        normal[t] = l > 0.0 ? n / l : vec3(0.0, 1.0, 0.0);
        weight[t] = sliver[t] ? 0.0 : l;
    }

    // Edges sorted by their two corners, linked in a circle per edge
    struct Edge
    {
        uint64_t key;
        uint32_t tri;
    };
    std::vector<Edge> edges(triangles * 3);
    for (size_t t = 0; t < triangles; ++t)
        for (size_t e = 0; e < 3; ++e)
        {
            uint32_t a = corner[t * 3 + e];
            uint32_t b = corner[t * 3 + (e + 1) % 3];
            if (a > b)
                std::swap(a, b);
            edges[t * 3 + e] = {(static_cast<uint64_t>(a) << 32) | b, static_cast<uint32_t>(t)};
        }
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b)
              { return a.key != b.key ? a.key < b.key : a.tri < b.tri; });
    std::vector<uint32_t> offset(triangles + 1, 0);
    const auto forPairs = [&edges](auto&& fn)
    {
        for (size_t i = 0; i < edges.size();)
        {
            size_t j = i + 1;
            while (j < edges.size() && edges[j].key == edges[i].key)
                ++j;
            for (size_t a = i; a < j; ++a)
                for (size_t b = i; b < j; ++b)
                    if (a != b)
                        fn(edges[a].tri, edges[b].tri);
            i = j;
        }
    };
    forPairs([&offset](uint32_t a, uint32_t) { ++offset[a + 1]; });
    for (size_t t = 0; t < triangles; ++t)
        offset[t + 1] += offset[t];
    std::vector<uint32_t> neighbour(offset.back());
    {
        std::vector<uint32_t> next(offset.begin(), offset.end() - 1);
        forPairs([&](uint32_t a, uint32_t b) { neighbour[next[a]++] = b; });
    }

    constexpr uint32_t kNone = UINT32_MAX;
    std::vector<uint32_t> surface(triangles, kNone);
    std::vector<uint32_t> queue;
    uint32_t count = 0;
    for (int pass = 0; pass < 2; ++pass)  // slivers only start a surface if nothing reached them
        for (size_t t = 0; t < triangles; ++t)
        {
            if (surface[t] != kNone || (pass == 0 && sliver[t]))
                continue;
            queue.assign(1, static_cast<uint32_t>(t));
            surface[t] = count;
            for (size_t head = 0; head < queue.size(); ++head)
            {
                const uint32_t cur = queue[head];
                for (uint32_t k = offset[cur]; k < offset[cur + 1]; ++k)
                {
                    const uint32_t nb = neighbour[k];
                    if (surface[nb] != kNone || id[nb] != id[cur])
                        continue;
                    if (sliver[nb])
                        normal[nb] = normal[cur];
                    else if (dotProduct(normal[cur], normal[nb]) <= 0.82)
                        continue;
                    surface[nb] = count;
                    queue.push_back(nb);
                }
            }
            ++count;
        }
    if (!faceIds.empty())
    {
        count = static_cast<uint32_t>(faceIds.size());
        for (size_t t = 0; t < triangles; ++t)
        {
            const auto it = std::find(faceIds.begin(), faceIds.end(), id[t]);
            surface[t] = it == faceIds.end() ? 0 : static_cast<uint32_t>(it - faceIds.begin());
        }
    }
    out.surfaceCount = count;

    // Triangles around each corner
    std::vector<uint32_t> around(vertices + 1, 0);
    for (uint32_t v : corner)
        ++around[v + 1];
    for (size_t v = 0; v < vertices; ++v)
        around[v + 1] += around[v];
    std::vector<uint32_t> incident(corner.size());
    {
        std::vector<uint32_t> next(around.begin(), around.end() - 1);
        for (size_t i = 0; i < corner.size(); ++i)
            incident[next[corner[i]]++] = static_cast<uint32_t>(i / 3);
    }

    out.indices.resize(corner.size());
    struct Direction
    {
        vec3 normal;
        double weight;
    };
    struct Placed
    {
        vec3 normal;
        uint32_t surface;
        uint32_t id;
        uint32_t index;
    };
    std::vector<Direction> directions;
    std::vector<Placed> placed;
    for (size_t v = 0; v < vertices; ++v)
    {
        directions.clear();
        placed.clear();
        for (uint32_t k = around[v]; k < around[v + 1]; ++k)
        {
            const uint32_t t = incident[k];
            bool found = false;
            for (Direction& d : directions)
                if (dotProduct(d.normal, normal[t]) > 1.0 - 1e-9)
                {
                    d.weight += weight[t];
                    found = true;
                    break;
                }
            if (!found)
                directions.push_back({normal[t], weight[t]});
        }
        for (uint32_t k = around[v]; k < around[v + 1]; ++k)
        {
            const uint32_t t = incident[k];
            vec3 sum(0.0, 0.0, 0.0);
            for (const Direction& d : directions)
                if (dotProduct(d.normal, normal[t]) > 0.707)
                    sum = sum + d.normal * d.weight;
            const double l = length(sum);
            const vec3 n = l > 0.0 ? sum / l : normal[t];
            uint32_t index = kNone;
            for (const Placed& p : placed)
                if (p.surface == surface[t] && p.id == id[t] &&
                    dotProduct(p.normal, n) > 1.0 - 1e-7)
                    index = p.index;
            if (index == kNone)
            {
                index = static_cast<uint32_t>(out.surface.size());
                placed.push_back({n, surface[t], id[t], index});
                const vec3 p = position(static_cast<uint32_t>(v));
                for (int a = 0; a < 3; ++a)
                {
                    out.positions.push_back(static_cast<float>(p[a]));
                    out.normals.push_back(static_cast<float>(n[a]));
                }
                out.surface.push_back(surface[t]);
                out.originalId.push_back(id[t]);
            }
            for (size_t c = 0; c < 3; ++c)
                if (corner[t * size_t{3} + c] == v)
                    out.indices[t * size_t{3} + c] = index;
        }
    }
    return out;
}

}  // namespace

DrawMesh drawMesh(const Solid& solid, const std::vector<uint32_t>& faceIds)
{
    const MeshGL64 gl = solid.GetMeshGL64();
    const size_t vertices = gl.NumVert();
    std::vector<vec3> points(vertices);
    for (size_t v = 0; v < vertices; ++v)
    {
        const double* p = &gl.vertProperties[v * static_cast<size_t>(gl.numProp)];
        points[v] = {p[0], p[1], p[2]};
    }
    std::vector<uint32_t> joined(vertices);
    std::iota(joined.begin(), joined.end(), 0u);
    for (size_t i = 0; i < gl.mergeFromVert.size(); ++i)
        joined[gl.mergeFromVert[i]] = static_cast<uint32_t>(gl.mergeToVert[i]);
    std::vector<uint32_t> corner(gl.triVerts.size());
    for (size_t i = 0; i < corner.size(); ++i)
        corner[i] = joined[gl.triVerts[i]];
    std::vector<uint32_t> id(corner.size() / 3, 0);
    for (size_t r = 0; r < gl.runOriginalID.size(); ++r)
        for (size_t t = gl.runIndex[r] / 3; t < gl.runIndex[r + 1] / 3; ++t)
            id[t] = gl.runOriginalID[r];
    return buildDrawMesh(points, corner, id, faceIds);
}

DrawMesh drawMesh(const float* positions, size_t strideFloats, size_t vertexCount,
                  const std::vector<uint32_t>& indices)
{
    std::vector<vec3> points;
    const std::vector<uint32_t> joined = joinPoints(positions, strideFloats, vertexCount, points);
    std::vector<uint32_t> corner;
    corner.reserve(indices.size());
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        if (indices[i] >= vertexCount || indices[i + 1] >= vertexCount ||
            indices[i + 2] >= vertexCount)
            continue;
        const uint32_t a = joined[indices[i]];
        const uint32_t b = joined[indices[i + 1]];
        const uint32_t c = joined[indices[i + 2]];
        if (a != b && b != c && c != a)
            corner.insert(corner.end(), {a, b, c});
    }
    return buildDrawMesh(points, corner, std::vector<uint32_t>(corner.size() / 3, 0), {});
}

EdgeMesh edgeMesh(const float* positions, size_t strideFloats, size_t vertexCount,
                  const std::vector<uint32_t>& indices)
{
    EdgeMesh out;
    std::vector<vec3> points;
    const std::vector<uint32_t> joined = joinPoints(positions, strideFloats, vertexCount, points);
    std::vector<uint64_t> edges;
    edges.reserve(indices.size());
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
        for (size_t e = 0; e < 3; ++e)
        {
            const uint32_t a = joined[indices[i + e]];
            const uint32_t b = joined[indices[i + (e + 1) % 3]];
            if (a != b)
                edges.push_back((static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b));
        }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    out.indices.reserve(edges.size() * 2);
    for (uint64_t e : edges)
    {
        out.indices.push_back(static_cast<uint32_t>(e >> 32));
        out.indices.push_back(static_cast<uint32_t>(e & 0xFFFFFFFFu));
    }
    out.positions.reserve(points.size() * 3);
    for (const vec3& p : points)
        for (int a = 0; a < 3; ++a)
            out.positions.push_back(static_cast<float>(p[a]));
    return out;
}

}  // namespace geometry::ops
