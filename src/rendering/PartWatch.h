#pragma once

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "utils/math/Mat4.h"
#include "utils/math/Vec3.h"

namespace rendering
{

// Notices when an edit itself moves the watched part out of the view. The camera is never a reason:
// after zooming in or turning, nothing happens until the part's own size, position, rotation or
// scale changes. If the part was already partly outside, as in a close look at a detail, small
// steps keep the view and only a clear change of size or place counts.
class PartWatch
{
   public:
    using Points = std::vector<utils::math::Vec3f>;

    // `corners` is the part's box in its own space, `visible` tells whether world points are all in
    // view now. True when the view should move to show the part.
    bool changedOutOfView(const std::string& part, const Points& corners,
                          const utils::math::Mat4f& place,
                          const std::function<bool(const Points&)>& visible)
    {
        Points world;
        world.reserve(corners.size());
        for (const auto& c : corners)
            world.push_back(place * c);
        std::array<float, 16> matrix;
        for (size_t i = 0; i < 16; ++i)
            matrix[i] = place(i / 4, i % 4);

        const bool changed = part == m_part && (corners != m_corners || matrix != m_matrix);
        const bool leaves =
            changed && !visible(world) && (clearChange(m_world, world) || visible(m_world));
        m_part = part;
        m_corners = corners;
        m_matrix = matrix;
        m_world = std::move(world);
        return leaves;
    }

   private:
    // Whether a corner moved by more than a quarter of the box's diagonal
    static bool clearChange(const Points& before, const Points& after)
    {
        if (before.empty() || before.size() != after.size())
            return false;
        const float limit = (before.back() - before.front()).length() * 0.25f;
        for (size_t i = 0; i < before.size(); ++i)
            if ((after[i] - before[i]).length() > limit)
                return true;
        return false;
    }

    std::string m_part;
    Points m_corners;
    Points m_world;
    std::array<float, 16> m_matrix{};
};

}  // namespace rendering
