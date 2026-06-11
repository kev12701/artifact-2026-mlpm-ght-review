#ifndef POLY_H
#define POLY_H

#include <iostream>
#include <vector>
#include <omp.h>
#include <algorithm>
struct Point {
    Point() = default;
    int x,y;
};

struct BoundingBox {
    Point bottomLeft, topRight;
};

struct alignas(16) Corner {
    int32_t x, y;
    uint16_t len_in;
    uint16_t len_out;
    uint8_t type;
    uint8_t layer;
    uint16_t reserved;
};

struct PatternOffset {
    int32_t dx, dy;
    uint16_t corner_index;
};

struct OffsetSpan {
    const PatternOffset* begin_ptr;
    uint32_t count;

    const PatternOffset* begin() const { return begin_ptr; }
    const PatternOffset* end() const { return begin_ptr + count; }
    bool empty() const { return count == 0; }
};

struct Polygon {
    uint8_t layerIdx;
    std::vector<Point> points;

    static inline bool StrictlyInside(const Point& point, const BoundingBox& box) {
        return point.x > box.bottomLeft.x && point.x < box.topRight.x &&
               point.y > box.bottomLeft.y && point.y < box.topRight.y;
    }

    static inline bool EdgeIntersectsBoxBoundary(const Point& a,
                                                 const Point& b,
                                                 const BoundingBox& box) {
        if (!StrictlyInside(a, box) || !StrictlyInside(b, box)) {
            return true;
        }

        if (a.x == b.x) {
            return (a.x == box.bottomLeft.x || a.x == box.topRight.x);
        }
        if (a.y == b.y) {
            return (a.y == box.bottomLeft.y || a.y == box.topRight.y);
        }
        return true;
    }

    static inline bool IsTrueCorner(const Point& prev,
                                    const Point& curr,
                                    const Point& next,
                                    const BoundingBox& box) {
        return !EdgeIntersectsBoxBoundary(prev, curr, box) &&
               !EdgeIntersectsBoxBoundary(curr, next, box);
    }

    inline void ExtractCornersRect(std::vector<Corner>& corners,
                                   const BoundingBox* true_corner_box = nullptr) const {
    if (points.size() != 4) return;

	    // 找到矩形的边界
	    int32_t min_x = points[0].x;
    int32_t min_y = points[0].y;
    int32_t max_x = points[0].x;
    int32_t max_y = points[0].y;
    
	    for (int i = 1; i < 4; ++i) {
        if (points[i].x < min_x) min_x = points[i].x;
        if (points[i].x > max_x) max_x = points[i].x;
        if (points[i].y < min_y) min_y = points[i].y;
        if (points[i].y > max_y) max_y = points[i].y;
	    }

        if (true_corner_box != nullptr) {
            if (min_x <= true_corner_box->bottomLeft.x ||
                min_y <= true_corner_box->bottomLeft.y ||
                max_x >= true_corner_box->topRight.x ||
                max_y >= true_corner_box->topRight.y) {
                return;
            }
        }

    // 计算宽度和高度
    uint16_t width = static_cast<uint16_t>(max_x - min_x);
    uint16_t height = static_cast<uint16_t>(max_y - min_y);
    
    // 使用左下角作为代表点
    int32_t rect_x = min_x;
    int32_t rect_y = min_y;
    
    // 为矩形定义一个特殊的type值
    // 正常拐角的type是: (dir_in_code << 2) | dir_out_code
    // 其中dir_in_code和dir_out_code各2位，取值范围0-3
    // 但正常的拐角不可能有 dir_in_code == dir_out_code（同方向）
    // 所以我们可以用 dir_in_code == dir_out_code 的值作为矩形标记
    // 比如：0b0000, 0b0101, 0b1010, 0b1111
    
    const uint8_t RECT_TYPE = 0x00;  // 使用 0b0000 作为矩形的特殊标记
    const uint8_t layer = static_cast<uint8_t>(this->layerIdx);
    
    // 添加到角点列表
    size_t old_size = corners.size();
    corners.resize(old_size + 1);
    corners[old_size] = {
        rect_x,           // 左下角x
        rect_y,           // 左下角y
        width,            // len_in 存宽度
        height,           // len_out 存高度
        RECT_TYPE,        // 特殊type标记
        layer,            // 图层
        0                 // reserved
    };
}
    inline void ExtractCorners(std::vector<Corner>& corners,
                               const BoundingBox* true_corner_box = nullptr) const  {
        const size_t n = points.size();
        if (n == 4) {
            ExtractCornersRect(corners, true_corner_box);
            return;
        }
        const size_t old_size = corners.size();
        corners.resize(old_size + n);
        size_t out_count = 0;
        Corner* out_ptr = corners.data() + old_size;

        const Point* ptr = points.data();
 
        const Point* p_prev = &ptr[n - 1];
        const Point* p_curr = &ptr[0];

        int dx_in = p_curr->x - p_prev->x;
        int dy_in = p_curr->y - p_prev->y;
        uint16_t len_in = std::abs(dx_in + dy_in);
        const uint8_t layer = static_cast<uint8_t>(this->layerIdx);

        uint8_t dir_in_code = ((dx_in > 0) << 1) | ((dy_in > 0) & 0x1);
        
        const size_t loop_end = n - 1;
        for (size_t i = 0; i < loop_end; ++i) {
            const Point* p_next = &ptr[i + 1];

            int dx_out = p_next->x - p_curr->x;
            int dy_out = p_next->y - p_curr->y;
            uint16_t len_out = std::abs(dx_out + dy_out);
            uint8_t dir_out_code = ((dx_out > 0) << 1) | ((dy_out > 0) & 0x1);
            uint8_t type = (dir_in_code << 2) | dir_out_code;
            
            if (true_corner_box == nullptr ||
                IsTrueCorner(*p_prev, *p_curr, *p_next, *true_corner_box)) {
                out_ptr[out_count++] = {
                        p_curr->x, p_curr->y, len_in, len_out, type, layer, 0};
            }

            dx_in = dx_out;
            dy_in = dy_out;
            len_in = len_out;
            dir_in_code = dir_out_code;
            p_prev = p_curr;
            p_curr = p_next;
        }

        {
            const Point* p_next = &ptr[0];
            int dx_out = p_next->x - p_curr->x;
            int dy_out = p_next->y - p_curr->y;
            uint16_t len_out = std::abs(dx_out + dy_out);
            uint8_t dir_out_code = ((dx_out > 0) << 1) | ((dy_out > 0) & 0x1);
            uint8_t type = (dir_in_code << 2) | dir_out_code;
            if (true_corner_box == nullptr ||
                IsTrueCorner(*p_prev, *p_curr, *p_next, *true_corner_box)) {
                out_ptr[out_count++] = {
                        p_curr->x, p_curr->y, len_in, len_out, type, layer, 0};
            }
        }
        corners.resize(old_size + out_count);
    }
};

inline BoundingBox PolygonBoundingBox(const Polygon& polygon) {
    BoundingBox box;
    bool first = true;
    for (const Point& point : polygon.points) {
        if (first) {
            box.bottomLeft = point;
            box.topRight = point;
            first = false;
        } else {
            box.bottomLeft.x = std::min(box.bottomLeft.x, point.x);
            box.bottomLeft.y = std::min(box.bottomLeft.y, point.y);
            box.topRight.x = std::max(box.topRight.x, point.x);
            box.topRight.y = std::max(box.topRight.y, point.y);
        }
    }
    return box;
}

inline bool PolygonIsRectangleBox(const Polygon& polygon, const BoundingBox& box) {
    if (polygon.points.size() != 4 ||
        box.bottomLeft.x >= box.topRight.x ||
        box.bottomLeft.y >= box.topRight.y) {
        return false;
    }

    bool has_bottom_left = false;
    bool has_bottom_right = false;
    bool has_top_left = false;
    bool has_top_right = false;
    for (const Point& point : polygon.points) {
        if (point.x == box.bottomLeft.x && point.y == box.bottomLeft.y) {
            has_bottom_left = true;
        } else if (point.x == box.topRight.x && point.y == box.bottomLeft.y) {
            has_bottom_right = true;
        } else if (point.x == box.bottomLeft.x && point.y == box.topRight.y) {
            has_top_left = true;
        } else if (point.x == box.topRight.x && point.y == box.topRight.y) {
            has_top_right = true;
        } else {
            return false;
        }
    }
    return has_bottom_left && has_bottom_right && has_top_left && has_top_right;
}

#endif // POLY_H
