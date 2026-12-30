#include "clusterloader.h"

#include <iterator>
#include <stdexcept>
#include <sstream>

#include "voxel/voxelcluster.h"
#include "voxel/voxel.h"
#include "colorcoder.h"

#include <cassert>

namespace {
    // Loading such a file anyway would silently turn every module into plain hull.
    const char* const UntypedError = "untyped voxel cluster; convert it with tools/ship-designs.py migrate";
}

ClusterLoader::ClusterLoader():
    m_inputStream(nullptr),
    m_dimensions(0,0,0)
{

}

void ClusterLoader::load(const std::string &filename, std::vector<Voxel*> *list){
    m_inputStream = new std::ifstream(filename, std::ios::in | std::ios::binary);

    if (m_inputStream->fail()) {
        throw std::runtime_error("file " + std::string(filename) + " not found");
    }

    const size_t dot = filename.find_last_of('.');
    assert(dot != std::string::npos);

    std::string extension = filename.substr(dot + 1);
    if (extension.compare("csv") == 0) {
        loadCsv(list);
    } else if (extension.compare("vxl") == 0) {
        loadVxl(list);
    } else {
        throw std::runtime_error("unknown voxel cluster file type: " + filename);
    }
}

void ClusterLoader::loadCsv(std::vector<Voxel*> *list){
    readDimensionsCsv();
    readCsv(list);
}

void ClusterLoader::loadVxl(std::vector<Voxel*> *list) {
    std::string content((std::istreambuf_iterator<char>(*m_inputStream)), std::istreambuf_iterator<char>());
    m_inputStream->close();
    readVxl(content, list);
}

// Run-length format, see tools/ship-designs.py (encode_vxl): header, palette, then
// (palette index, run length) pairs over all cells in CSV order.
void ClusterLoader::readVxl(const std::string& content, std::vector<Voxel*> *list) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(content.data());
    const size_t size = content.size();
    size_t pos = 0;
    const auto need = [&](size_t count) {
        if (pos + count > size) throw std::runtime_error("truncated .vxl voxel cluster");
    };
    const auto u16 = [&]() { need(2); const int v = bytes[pos] | bytes[pos + 1] << 8; pos += 2; return v; };
    const auto varint = [&]() {
        uint32_t value = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            need(1);
            const unsigned char byte = bytes[pos++];
            value |= static_cast<uint32_t>(byte & 127) << shift;
            if (byte < 128) return value;
        }
        throw std::runtime_error("invalid .vxl varint");
    };

    if (size < 11 || content.compare(0, 4, "VXL1") != 0) throw std::runtime_error("not a .vxl voxel cluster");
    pos = 4;
    const int width = u16(), height = u16(), depth = u16();
    need(1);
    if (bytes[pos++] == 0) throw std::runtime_error(UntypedError);
    m_dimensions = glm::ivec3(width, height - 1, depth);

    std::vector<uint32_t> palette(varint());
    for (uint32_t& code : palette) {
        need(4);
        code = bytes[pos] | bytes[pos + 1] << 8 | bytes[pos + 2] << 16 | static_cast<uint32_t>(bytes[pos + 3]) << 24;
        pos += 4;
    }

    const uint64_t total = static_cast<uint64_t>(width) * height * depth;
    uint64_t cellIndex = 0;
    while (cellIndex < total) {
        const uint32_t index = varint();
        const uint32_t run = varint();
        if (index >= palette.size() || run == 0 || cellIndex + run > total)
            throw std::runtime_error("corrupt .vxl voxel cluster");
        const uint32_t code = palette[index];
        for (uint32_t i = 0; i < run; ++i, ++cellIndex) {
            if (code == 0) continue;
            const int x = static_cast<int>(cellIndex % width);
            const int z = static_cast<int>(cellIndex / width % depth);
            const int y = height - 1 - static_cast<int>(cellIndex / (static_cast<uint64_t>(width) * depth));
            const glm::ivec3 cell(x, y, z);
            list->push_back(new TypedVoxel(cell, code & 0xFFFFFF, code >> 28, (code >> 24) & 0xF));
        }
    }
}

void ClusterLoader::readDimensionsCsv(){
    std::string line;
    getline(*m_inputStream, line);

    std::vector<std::string> subStrings;
    splitStr(line, ',', subStrings);

    m_dimensions.x = stoi(subStrings[0]);
    m_dimensions.y = stoi(subStrings[1]) - 1;
    m_dimensions.z = stoi(subStrings[2]);
    std::string format = subStrings.size() > 3 ? subStrings[3] : "";
    format.erase(format.find_last_not_of(" \r\n") + 1);
    if (format.empty()) throw std::runtime_error(UntypedError);
    if (format != "typed") throw std::runtime_error("unknown voxel cluster format " + format);
}

void ClusterLoader::readCsv(std::vector<Voxel*> *list){
    glm::ivec3 cell(0, 0, 0);
    std::string line;
    std::vector<std::string> voxelStrings;
    cell.y = m_dimensions.y;
    while (cell.y > -1){
        cell.z = 0;
        while (cell.z < m_dimensions.z){
            cell.x = 0;
            getline(*m_inputStream, line);
            voxelStrings.clear();
            splitStr(line, ',', voxelStrings);
            while (cell.x < m_dimensions.x){
                // #TGRRGGBB: type nibble, group nibble, visual RGB
                uint32_t code = std::stoul(voxelStrings[cell.x].substr(1, 8), nullptr, 16);
                if (code != 0)
                    list->push_back(new TypedVoxel(cell, code & 0xFFFFFF, code >> 28, (code >> 24) & 0xF));
                cell.x++;
            }
            cell.z++;
        }
        getline(*m_inputStream, line);
        cell.y--;
    }

}

void ClusterLoader::splitStr(const std::string &s, char delim, std::vector<std::string> &elems) {
    std::istringstream ss(s);
    std::string item;
    while (getline(ss, item, delim)) {
        elems.push_back(item);
    }
}

