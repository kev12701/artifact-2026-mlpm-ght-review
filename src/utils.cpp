#include "utils.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>

namespace {

std::vector<Point> ParsePointList(const std::string& line) {
    std::vector<Point> points;
    static const std::regex point_regex(R"(\((-?\d+),\s*(-?\d+)\))");
    auto begin = std::sregex_iterator(line.begin(), line.end(), point_regex);
    auto end = std::sregex_iterator();
    for (auto it = begin; it != end; ++it) {
        points.push_back({
                std::stoi((*it)[1].str()),
                std::stoi((*it)[2].str())});
    }
    return points;
}

bool SamePoint(const Point& lhs, const Point& rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y;
}

BoundingBox MakeBox(const Point& a, const Point& b) {
    return {
            {std::min(a.x, b.x), std::min(a.y, b.y)},
            {std::max(a.x, b.x), std::max(a.y, b.y)}};
}

bool ValidArea(const BoundingBox& box) {
    return box.bottomLeft.x < box.topRight.x &&
           box.bottomLeft.y < box.topRight.y;
}

void AddUniquePoint(std::vector<Point>& points, const Point& point) {
    if (std::any_of(points.begin(), points.end(), [&](const Point& current) {
            return SamePoint(current, point);
        })) {
        return;
    }
    points.push_back(point);
}

void BuildEdgeMoveDerivedData(EdgeMovePolygon& polygon) {
    const size_t n = std::min(polygon.base_points.size(),
                              polygon.variant_points.size());
    if (n == 0) {
        return;
    }

    std::vector<uint8_t> changed(n, 0);
    for (size_t i = 0; i < n; ++i) {
        changed[i] = !SamePoint(polygon.base_points[i], polygon.variant_points[i]);
    }

    for (size_t i = 0; i < n; ++i) {
        if (!changed[i]) {
            continue;
        }
        const size_t prev = (i + n - 1) % n;
        const size_t next = (i + 1) % n;
        AddUniquePoint(polygon.excluded_corner_points, polygon.base_points[prev]);
        AddUniquePoint(polygon.excluded_corner_points, polygon.base_points[i]);
        AddUniquePoint(polygon.excluded_corner_points, polygon.base_points[next]);

        const BoundingBox point_sweep =
                MakeBox(polygon.base_points[i], polygon.variant_points[i]);
        if (ValidArea(point_sweep)) {
            polygon.flexible_regions.push_back({point_sweep});
        }
    }

    for (size_t i = 0; i < n; ++i) {
        const size_t next = (i + 1) % n;
        if (!changed[i] && !changed[next]) {
            continue;
        }

        AddUniquePoint(polygon.excluded_corner_points, polygon.base_points[i]);
        AddUniquePoint(polygon.excluded_corner_points, polygon.base_points[next]);

        const int32_t min_x = std::min({
                polygon.base_points[i].x,
                polygon.base_points[next].x,
                polygon.variant_points[i].x,
                polygon.variant_points[next].x});
        const int32_t min_y = std::min({
                polygon.base_points[i].y,
                polygon.base_points[next].y,
                polygon.variant_points[i].y,
                polygon.variant_points[next].y});
        const int32_t max_x = std::max({
                polygon.base_points[i].x,
                polygon.base_points[next].x,
                polygon.variant_points[i].x,
                polygon.variant_points[next].x});
        const int32_t max_y = std::max({
                polygon.base_points[i].y,
                polygon.base_points[next].y,
                polygon.variant_points[i].y,
                polygon.variant_points[next].y});
        BoundingBox box{{min_x, min_y}, {max_x, max_y}};
        if (ValidArea(box)) {
            polygon.flexible_regions.push_back({box});
        }
    }
}

bool StartsWithBracketPolygon(const std::string& line) {
    const auto first = std::find_if_not(line.begin(), line.end(), [](unsigned char ch) {
        return std::isspace(ch) != 0;
    });
    return first != line.end() && *first == '[';
}

}  // namespace

EdgeMoveSpec LoadEdgeMoveSpec(const std::string& path) {
    EdgeMoveSpec spec;
    if (path.empty()) {
        return spec;
    }

    std::ifstream input(path);
    if (!input) {
        std::cerr << "Warning: cannot open edge_move file: " << path << "\n";
        return spec;
    }

    std::vector<Point> previous_polygon;
    std::string line;
    bool reading_marker = false;
    while (std::getline(input, line)) {
        std::string lowered = line;
        std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                       [](unsigned char ch) {
                           return static_cast<char>(std::tolower(ch));
                       });
        if (lowered.find("marker") != std::string::npos) {
            reading_marker = true;
            continue;
        }
        if (lowered.find("pattern") != std::string::npos) {
            reading_marker = false;
            continue;
        }

        std::vector<Point> points = ParsePointList(line);
        if (points.empty()) {
            continue;
        }

        if (reading_marker) {
            bool first = true;
            for (const Point& point : points) {
                if (first) {
                    spec.marker.bottomLeft = point;
                    spec.marker.topRight = point;
                    first = false;
                } else {
                    spec.marker.bottomLeft.x = std::min(spec.marker.bottomLeft.x, point.x);
                    spec.marker.bottomLeft.y = std::min(spec.marker.bottomLeft.y, point.y);
                    spec.marker.topRight.x = std::max(spec.marker.topRight.x, point.x);
                    spec.marker.topRight.y = std::max(spec.marker.topRight.y, point.y);
                }
            }
            spec.has_marker = true;
            continue;
        }

        if (StartsWithBracketPolygon(line)) {
            if (previous_polygon.empty() ||
                previous_polygon.size() != points.size()) {
                std::cerr << "Warning: ignored malformed edge_move variant in "
                          << path << "\n";
                continue;
            }

            EdgeMovePolygon move_polygon;
            move_polygon.base_points = previous_polygon;
            move_polygon.variant_points = std::move(points);
            BuildEdgeMoveDerivedData(move_polygon);
            if (!move_polygon.flexible_regions.empty()) {
                spec.polygons.push_back(std::move(move_polygon));
            }
        } else {
            spec.pattern_polygons.push_back(points);
            previous_polygon = std::move(points);
        }
    }
    return spec;
}

bool Config::initialize(const std::string& configPath) {
    try {
        YAML::Node config = YAML::LoadFile(configPath);
        pattern_path = config["pattern_path"].as<std::string>();
        pattern_marker = config["pattern_marker"].as<std::string>();
        pattern_cell = config["pattern_cell"].as<std::string>();
        pattern_layers = config["pattern_layers"].as<std::vector<std::string>>();
        layout_path = config["layout_path"].as<std::string>();
        target_cell = config["target_cell"].as<std::string>();
        target_layers = config["target_layers"].as<std::vector<std::string>>();
        output_path = config["output_path"].as<std::string>();
        rotation = config["rotation"].as<std::vector<std::string>>();
        mirror = config["mirror"].as<std::vector<std::string>>();
        reverse = config["reverse"].as<std::string>();
        unit = config["unit"].as<double>();
        edge_move_path.clear();
        if (config["edge_move"]) {
            edge_move_path = config["edge_move"].as<std::string>();
        }
        true_corner = false;
        if (config["true_corner"]) {
            const std::string value = config["true_corner"].as<std::string>();
            true_corner = (value == "1" || value == "true" || value == "True" || value == "TRUE");
        }
        exact_match = false;
        if (config["exact_match"]) {
            const std::string value = config["exact_match"].as<std::string>();
            exact_match = (value == "1" || value == "true" || value == "True" || value == "TRUE");
        }
        if (!edge_move_path.empty()) {
            true_corner = true;
            rotation = {"all"};
            mirror = {"all"};
        }
        return true;
    } catch (const YAML::Exception& e) {
        std::cerr << "Error loading config file: " << e.what() << std::endl;
        return false;
    }
}

DataLoader::DataLoader() {
    Config &config = Config::getInstance();
    gdstk::Library libLayout = gdstk::read_gds(
        Config::getInstance().getLayoutPath().c_str(), config.getUnit(), 0, nullptr, nullptr);
    
    gdstk::Cell* cellLayout = libLayout.get_cell(Config::getInstance().getTargetCell().c_str()); 
    if (cellLayout == nullptr) {
        std::cerr << "Error: layout cell not found" << std::endl;
        return;
    }

    std::vector<std::string> layoutLayers = Config::getInstance().getTargetLayers();
    std::vector<std::string> patternLayers = Config::getInstance().getPatternLayers();

    for (int i = 0; i < layoutLayers.size(); i++) {
        gdstk::Tag tag = TransferTag(layoutLayers[i]);
        gdstk::Array<gdstk::Polygon*> polygons = {};
        cellLayout->get_polygons(true, false, -1, true, tag, polygons);
        layout[i] = polygons;
    }

    if (Config::getInstance().getEdgeMoveEnabled()) {
        gdstk::Vec2 p3, p4;
        cellLayout->bounding_box(p3, p4);
        mainArea.bottomLeft.x = p3.x;
        mainArea.bottomLeft.y = p3.y;
        mainArea.topRight.x = p4.x;
        mainArea.topRight.y = p4.y;
        std::cout << "Layout Size: w=" << mainArea.topRight.x - mainArea.bottomLeft.x
                  << " h=" << mainArea.topRight.y - mainArea.bottomLeft.y << std::endl;
        return;
    }

    gdstk::Library libPattern = gdstk::read_gds(
        Config::getInstance().getPatternPath().c_str(), config.getUnit(), 0, nullptr, nullptr);
    gdstk::Cell* cellPattern = libPattern.get_cell(Config::getInstance().getPatternCell().c_str());
    if (cellPattern == nullptr) {
        std::cerr << "Error: pattern cell not found" << std::endl;
        return;
    }

    for (int i = 0; i < patternLayers.size(); i++) {
        gdstk::Tag tag = TransferTag(patternLayers[i]);
        gdstk::Array<gdstk::Polygon*> polygons = {};
        cellPattern->get_polygons(true, false, -1, true, tag, polygons);
        pattern[i] = polygons;
    }

    gdstk::Tag marker_tag = TransferTag(Config::getInstance().getPatternMarker());
    gdstk::Array<gdstk::Polygon*> marker_polygons = {};
    cellPattern->get_polygons(true, false, -1, true, marker_tag, marker_polygons);

    if (marker_polygons.count > 0) {
        bool first_point = true;
        for (uint64_t i = 0; i < marker_polygons.count; ++i) {
            const gdstk::Polygon* polygon = marker_polygons[i];
            if (polygon == nullptr) {
                continue;
            }
            for (uint64_t j = 0; j < polygon->point_array.count; ++j) {
                const gdstk::Vec2& pt = polygon->point_array[j];
                if (first_point) {
                    marker.bottomLeft.x = marker.topRight.x = pt.x;
                    marker.bottomLeft.y = marker.topRight.y = pt.y;
                    first_point = false;
                } else {
                    if (pt.x < marker.bottomLeft.x) marker.bottomLeft.x = pt.x;
                    if (pt.y < marker.bottomLeft.y) marker.bottomLeft.y = pt.y;
                    if (pt.x > marker.topRight.x) marker.topRight.x = pt.x;
                    if (pt.y > marker.topRight.y) marker.topRight.y = pt.y;
                }
            }
        }
    } else {
        gdstk::Vec2 p1, p2;
        cellPattern->bounding_box(p1, p2);
        marker.bottomLeft.x = p1.x;
        marker.bottomLeft.y = p1.y;
        marker.topRight.x = p2.x;
        marker.topRight.y = p2.y;
    }

    gdstk::Vec2 p3,p4;
    cellLayout->bounding_box(p3, p4);
    mainArea.bottomLeft.x = p3.x;
    mainArea.bottomLeft.y = p3.y;
    mainArea.topRight.x = p4.x;
    mainArea.topRight.y = p4.y;
    std::cout << "Layout Size: w=" << mainArea.topRight.x - mainArea.bottomLeft.x << " h=" << mainArea.topRight.y - mainArea.bottomLeft.y << std::endl;
    std::cout << "Pattern Size: w=" << marker.topRight.x - marker.bottomLeft.x << " h=" << marker.topRight.y - marker.bottomLeft.y << std::endl;
}
