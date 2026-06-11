#include "output.h"

uint32_t LoadConfig(char *argv[]) {
    std::string configPath = argv[1];
    if (argv == nullptr) {
        std::cerr << "No configuration file specified." << std::endl;
    }
    if (!Config::getInstance().initialize(configPath)) {
        std::cerr << "Failed to load configuration." << std::endl;
        return -1;
    }
    return 0;
}

void WriteGDS(DataLoader& dataLoader, std::vector<Point>& results) {
    char lib_name[] = "library";
    Config &config = Config::getInstance();
    gdstk::Library lib = {.name = lib_name, .unit = config.getUnit(), .precision = 1e-9};
    char contact_cell_name[] = "TOP";
    gdstk::Cell cell = {.name = contact_cell_name};
    lib.cell_array.append(&cell);

    gdstk::Tag t_marker = gdstk::make_tag(1, 3);
    float markerWidth = dataLoader.marker.topRight.x - dataLoader.marker.bottomLeft.x;
    float markerHeight = dataLoader.marker.topRight.y - dataLoader.marker.bottomLeft.y;
    for (auto p : results) {
        gdstk::Polygon* newPoly = (gdstk::Polygon*)gdstk::allocate_clear(sizeof(gdstk::Polygon));
        *newPoly = gdstk::rectangle(gdstk::Vec2{double(p.x),double(p.y)},
                                gdstk::Vec2{double(p.x)+markerWidth,double(p.y)+markerHeight}, t_marker);
        cell.polygon_array.append(newPoly);
    }
    lib.write_gds("example.gds", 0, nullptr);
}
