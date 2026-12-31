// When the view may move by itself: only after an edit that takes the part out of it, never because
// the camera moved
#include "check.h"
#include "rendering/Camera.h"
#include "rendering/PartWatch.h"
#include "rendering/ViewFit.h"

using rendering::Camera;
using rendering::PartWatch;
using utils::math::Mat4f;
using utils::math::Vec3f;
using Points = PartWatch::Points;

namespace
{

Points box(float w, float h, float d)
{
    Points p;
    for (int i = 0; i < 8; ++i)
        p.push_back({(i & 1 ? 0.5f : -0.5f) * w, i & 2 ? h : 0.0f, (i & 4 ? 0.5f : -0.5f) * d});
    return p;
}

struct Scene
{
    PartWatch watch;
    Camera camera;
    Points size = box(1.6f, 1.2f, 1.6f);
    Mat4f place = Mat4f::identity();

    bool visible(const Points& world) const
    {
        const auto m = camera.getScreenMatrix(0.5f, 0.0f);
        for (const Vec3f& p : world)
        {
            const float w = m(3, 0) * p.x + m(3, 1) * p.y + m(3, 2) * p.z + m(3, 3);
            const Vec3f n = m * p;
            if (w <= camera.nearPlane() || std::abs(n.x) > 1.0f || std::abs(n.y) > 1.0f)
                return false;
        }
        return true;
    }

    bool moves(const char* part = "Part_1")
    {
        return watch.changedOutOfView(part, size, place,
                                      [this](const Points& p) { return visible(p); });
    }

    void fit() { camera = *rendering::fitCamera(camera, size, {-0.15f, 0.15f, -0.3f, 0.3f}); }
};

}  // namespace

int main()
{
    {
        Scene s;
        s.fit();
        check(!s.moves(), "the first look at a part moves nothing");
        check(s.visible(s.size), "the fitted part is visible");
        for (int i = 0; i < 40; ++i)
        {
            s.camera.m_distance *= 0.85f;
            check(!s.moves(), "zooming in moves nothing back");
        }
        check(!s.visible(s.size), "the zoomed-in part is partly outside");
        for (int i = 0; i < 40; ++i)
        {
            s.camera.m_yaw += 0.2f;
            s.camera.m_target.x += 0.5f;
            check(!s.moves(), "turning and panning moves nothing back");
        }
    }
    {
        Scene s;
        s.fit();
        s.moves();
        s.size = box(1.65f, 1.2f, 1.6f);
        check(!s.moves(), "a small edit that stays in view moves nothing");
        s.size = box(6.0f, 15.0f, 6.0f);
        check(s.moves(), "a part that grows out of the view is shown");
        check(!s.moves(), "one edit moves the view only once");
    }
    {
        Scene s;
        s.fit();
        s.moves();
        s.place = Mat4f::translation({30.0f, 0.0f, 0.0f});
        check(s.moves(), "a part moved out of the view is shown");
        s.fit();
        s.place = Mat4f::identity();
        s.moves();
        s.place = Mat4f::scaling({9.0f, 9.0f, 9.0f});
        check(s.moves(), "a part scaled out of the view is shown");
    }
    {
        Scene s;
        s.fit();
        s.moves();
        s.camera.m_distance *= 0.2f;
        s.moves();
        s.size = box(1.65f, 1.2f, 1.6f);
        check(!s.moves(), "an edit during a close look keeps the close look");
        s.place = Mat4f::translation({0.1f, 0.0f, 0.0f});
        check(!s.moves(), "a small move during a close look keeps the close look");
        s.size = box(1.65f, 15.0f, 1.6f);
        check(s.moves(), "a part that was partly covered and grows a lot is shown");
        s.place = Mat4f::translation({30.0f, 0.0f, 0.0f});
        check(s.moves(), "a part that was partly covered and moves far is shown");
        s.camera.m_distance *= 0.5f;
        check(!s.moves(), "zooming in after a large edit moves nothing back");
        s.size = box(8.0f, 8.0f, 8.0f);
        check(!s.moves("Part_2"), "choosing another part moves nothing");
    }
    return report("view");
}
