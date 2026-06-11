#ifndef UTILS_H
#define UTILS_H

#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <yaml-cpp/yaml.h>

#include <unordered_map>
#ifndef _WIN32
#include <sys/resource.h>
#endif
#include "gdstk/gdstk.hpp"
#include "polygon.h"

struct EdgeMoveRegion {
    BoundingBox box;
};

struct EdgeMovePolygon {
    std::vector<Point> base_points;
    std::vector<Point> variant_points;
    std::vector<Point> excluded_corner_points;
    std::vector<EdgeMoveRegion> flexible_regions;
};

struct EdgeMoveSpec {
    std::vector<std::vector<Point>> pattern_polygons;
    std::vector<EdgeMovePolygon> polygons;
    BoundingBox marker{};
    bool has_marker = false;

    bool Enabled() const { return !polygons.empty(); }
};

EdgeMoveSpec LoadEdgeMoveSpec(const std::string& path);

class Timer {
public:
    using Clock = std::chrono::steady_clock;

    Timer() : start_time_(Clock::now()) {}

    void reset() {
        start_time_ = Clock::now();
    }

    double elapsed() const {
        auto end_time = Clock::now();
        return std::chrono::duration<double, std::milli>(end_time - start_time_).count();
    }

    double elapsed_seconds() const {
        return elapsed() / 1000.0;
    }

    ~Timer() {
        auto end_time = Clock::now();
        auto duration = std::chrono::duration<double, std::milli>(end_time - start_time_).count();
    }

private:
    std::chrono::time_point<Clock> start_time_;
};

class ProcessMemory {
public:
    static uint64_t CurrentRSSBytes() {
#ifndef _WIN32
        FILE* file = std::fopen("/proc/self/status", "r");
        if (file == nullptr) {
            return 0;
        }
        char line[256];
        uint64_t rss_kib = 0;
        while (std::fgets(line, sizeof(line), file) != nullptr) {
            if (std::sscanf(line, "VmRSS: %lu kB", &rss_kib) == 1) {
                std::fclose(file);
                return rss_kib * 1024ULL;
            }
        }
        std::fclose(file);
#endif
        return 0;
    }

    static uint64_t PeakRSSBytes() {
#ifndef _WIN32
        struct rusage usage {};
        if (getrusage(RUSAGE_SELF, &usage) != 0) {
            return 0;
        }
        return static_cast<uint64_t>(usage.ru_maxrss) * 1024ULL;
#else
        return 0;
#endif
    }

    static std::string ToMiBString(uint64_t bytes) {
        const double mib = static_cast<double>(bytes) / (1024.0 * 1024.0);
        std::ostringstream oss;
        oss.setf(std::ios::fixed);
        oss.precision(2);
        oss << mib << " MiB";
        return oss.str();
    }
};

class Config {
public:
    Config(const Config&) = delete;
    Config& operator=(const Config&) = delete;

    static Config& getInstance() {
        static Config instance;
        return instance;
    }

    bool initialize(const std::string& configPath);

    const std::string& getPatternPath() const { return pattern_path; }
    const std::string& getPatternMarker() const { return pattern_marker; }
    const std::string& getPatternCell() const { return pattern_cell; }
    const std::vector<std::string>& getPatternLayers() const { return pattern_layers; }
    const std::string& getLayoutPath() const { return layout_path; }
    const std::string& getTargetCell() const { return target_cell; }
    const std::vector<std::string>& getTargetLayers() const { return target_layers; }
    const std::string& getOutputPath() const { return output_path; }
    const std::vector<std::string>& getRotation() const { return rotation; }
    const std::vector<std::string>& getMirror() const { return mirror; }
    const std::string& getReverse() const { return reverse; }
    const std::string& getEdgeMovePath() const { return edge_move_path; }
    bool getEdgeMoveEnabled() const { return !edge_move_path.empty(); }
    bool getTrueCorner() const { return true_corner; }
    bool getExactMatch() const { return exact_match; }
    const double getUnit() const { return unit; }
private:
    Config() = default;

    std::string pattern_path;
    std::string pattern_marker;
    std::string pattern_cell;
    std::vector<std::string> pattern_layers;
    
    std::string layout_path;
    std::string target_cell;
    std::vector<std::string> target_layers;
    double unit;
    std::string output_path;
    std::string reverse;
    std::string edge_move_path;
    bool true_corner = false;
    bool exact_match = false;
    std::vector<std::string> rotation;
    std::vector<std::string> mirror;
};

class DataLoader {
public:
    DataLoader();

    BoundingBox marker;
    BoundingBox mainArea;
    std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>> layout;
    std::unordered_map<gdstk::Tag, gdstk::Array<gdstk::Polygon*>> pattern;

    std::vector<std::vector<Polygon>> polys;
    std::vector<Polygon> patternPolys;
    
    inline gdstk::Tag TransferTag(std::string layerTag) {
        size_t colonPos = layerTag.find(':');
        if (colonPos == std::string::npos) {
            return 0;
        }
        std::string layerStr = layerTag.substr(0, colonPos);
        std::string typeStr = layerTag.substr(colonPos + 1);
        uint32_t layer = std::stoi(layerStr);
        uint32_t type = std::stoi(typeStr);
        return ((uint64_t)type << 32) | (uint64_t)layer;
        //uint64_t s = layer+type;
        //return s;
    }
};
#endif // UTILS_H
