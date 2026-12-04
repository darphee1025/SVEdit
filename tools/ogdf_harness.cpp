// OGDF SugiyamaLayout 实验台：输出与 render_ogdf_style.py 约定的布局 JSON。
//
// 用法：ogdf_harness <input.txt> <out.json> [a|c|s] [层距] [节点距]
//   输入：N <id> <w> <h> 与 E <id> <src> <dst>，空行/以 # 开头的行忽略。
//   配置：a=Barycenter + 默认 Ranking（默认）
//         c=OptimalRanking + GreedyInsert
//         s=先跑 a，再把层序压成 6 层并固定间距（默认 160/40）
//   GridSifting 在实验所用 OGDF 2025.10-dev 上会段错误，故意不提供。
//
// 构建（OGDF 只作本机实验依赖，不随 SVEdit 分发）：
//   g++ -std=c++17 -O1 -I <ogdf>/include -I <ogdf-build>/include/ogdf-release
//     tools/ogdf_harness.cpp -o ogdf-harness <ogdf-build>/libOGDF.a
//     <ogdf-build>/libCOIN.a -lpthread

#include <ogdf/basic/Graph.h>
#include <ogdf/basic/GraphAttributes.h>
#include <ogdf/layered/BarycenterHeuristic.h>
#include <ogdf/layered/FastHierarchyLayout.h>
#include <ogdf/layered/GreedyInsertHeuristic.h>
#include <ogdf/layered/OptimalRanking.h>
#include <ogdf/layered/RankingModule.h>
#include <ogdf/layered/SugiyamaLayout.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace ogdf;

namespace {

constexpr int kSqueezedLayers = 6;

struct NodeInput {
    std::string id;
    double width = 0.0;
    double height = 0.0;
};

class PresetRanking : public RankingModule {
public:
    explicit PresetRanking(std::map<node, int> ranks) : m_ranks(std::move(ranks)) { }

    void call(const Graph &graph, NodeArray<int> &rank) override {
        // Sugiyama 传入的是未绑定 NodeArray，RankingModule 必须自己 init。
        rank.init(graph);
        for (const node graphNode : graph.nodes) {
            const auto found = m_ranks.find(graphNode);
            rank[graphNode] = found == m_ranks.end() ? 0 : found->second;
        }
    }

private:
    std::map<node, int> m_ranks;
};

struct EdgeInput {
    std::string id;
    std::string source;
    std::string target;
};

bool readInput(const std::string &path, std::vector<NodeInput> &nodes,
               std::vector<EdgeInput> &edges) {
    std::ifstream input(path);
    if (!input) {
        std::cerr << "无法读取输入: " << path << '\n';
        return false;
    }
    std::string line;
    int lineNumber = 0;
    while (std::getline(input, line)) {
        ++lineNumber;
        std::istringstream fields(line);
        std::string tag;
        fields >> tag;
        if (tag.empty() || tag[0] == '#')
            continue;
        if (tag == "N") {
            NodeInput node;
            if (!(fields >> node.id >> node.width >> node.height)
                || !std::isfinite(node.width) || !std::isfinite(node.height)
                || node.width <= 0.0 || node.height <= 0.0) {
                std::cerr << "输入第 " << lineNumber << " 行节点格式错误\n";
                return false;
            }
            nodes.push_back(node);
        } else if (tag == "E") {
            EdgeInput edge;
            if (!(fields >> edge.id >> edge.source >> edge.target)) {
                std::cerr << "输入第 " << lineNumber << " 行边格式错误\n";
                return false;
            }
            edges.push_back(edge);
        } else {
            std::cerr << "输入第 " << lineNumber << " 行未知记录: " << tag << '\n';
            return false;
        }
    }
    if (nodes.empty()) {
        std::cerr << "输入没有节点\n";
        return false;
    }
    return true;
}

void writePoint(std::ostream &out, const DPoint &point) {
    out << "{\"x\":" << point.m_x << ",\"y\":" << point.m_y << '}';
}

std::vector<DPoint> clippedPath(const edge &edgeRef, const GraphAttributes &attributes) {
    const node source = edgeRef->source();
    const node target = edgeRef->target();
    const DPoint sourceCenter(attributes.x(source), attributes.y(source));
    const DPoint targetCenter(attributes.x(target), attributes.y(target));

    std::vector<DPoint> bends;
    for (const DPoint &point : attributes.bends(edgeRef))
        bends.emplace_back(-point.m_y, point.m_x);

    const auto borderPoint = [&](node n, const DPoint &toward) {
        const double halfWidth = attributes.width(n) / 2.0;
        const double halfHeight = attributes.height(n) / 2.0;
        const DPoint center(attributes.x(n), attributes.y(n));
        const double dx = toward.m_x - center.m_x;
        const double dy = toward.m_y - center.m_y;
        if (std::abs(dx) < 1e-9 && std::abs(dy) < 1e-9)
            return center;
        double scale = 1e18;
        if (std::abs(dx) > 1e-9)
            scale = std::min(scale, (dx > 0 ? halfWidth : -halfWidth) / dx);
        if (std::abs(dy) > 1e-9)
            scale = std::min(scale, (dy > 0 ? halfHeight : -halfHeight) / dy);
        return DPoint(center.m_x + dx * scale, center.m_y + dy * scale);
    };

    std::vector<DPoint> result;
    result.push_back(borderPoint(source, bends.empty() ? targetCenter : bends.front()));
    for (const DPoint &point : bends) {
        if (std::hypot(point.m_x - result.back().m_x,
                       point.m_y - result.back().m_y) > 1e-6)
            result.push_back(point);
    }
    const DPoint end = borderPoint(target, bends.empty() ? sourceCenter : bends.back());
    if (std::hypot(end.m_x - result.back().m_x, end.m_y - result.back().m_y) > 1e-6)
        result.push_back(end);
    return result;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 3 || argc > 6) {
        std::cerr << "用法: " << argv[0]
                  << " <input.txt> <out.json> [a|c|r] [层距] [节点距]\n";
        return 2;
    }
    const std::string config = argc >= 4 ? argv[3] : "a";
    if (config != "a" && config != "c" && config != "s") {
        std::cerr << "未知配置: " << config << "（只支持 a、c 或 s）\n";
        return 2;
    }
    double layerDistance = config == "s" ? 160.0 : 64.0;
    double nodeDistance = config == "s" ? 40.0 : 46.0;
    try {
        if (argc >= 5)
            layerDistance = std::stod(argv[4]);
        if (argc >= 6)
            nodeDistance = std::stod(argv[5]);
    } catch (const std::exception &) {
        std::cerr << "层距/节点距必须是数字\n";
        return 2;
    }
    if (!std::isfinite(layerDistance) || layerDistance <= 0.0
        || !std::isfinite(nodeDistance) || nodeDistance <= 0.0) {
        std::cerr << "层距/节点距必须为正数\n";
        return 2;
    }

    std::vector<NodeInput> nodeInputs;
    std::vector<EdgeInput> edgeInputs;
    if (!readInput(argv[1], nodeInputs, edgeInputs))
        return 2;

    Graph graph;
    GraphAttributes attributes(graph, GraphAttributes::nodeGraphics
        | GraphAttributes::edgeGraphics);
    std::map<std::string, node> nodesById;
    for (const NodeInput &input : nodeInputs) {
        if (nodesById.count(input.id) != 0) {
            std::cerr << "重复节点 id: " << input.id << '\n';
            return 2;
        }
        const node graphNode = graph.newNode();
        attributes.width(graphNode) = input.width;
        attributes.height(graphNode) = input.height;
        nodesById[input.id] = graphNode;
    }
    std::vector<edge> graphEdges;
    graphEdges.reserve(edgeInputs.size());
    for (const EdgeInput &input : edgeInputs) {
        const auto source = nodesById.find(input.source);
        const auto target = nodesById.find(input.target);
        if (source == nodesById.end() || target == nodesById.end()) {
            std::cerr << "边 " << input.id << " 引用了不存在的节点: "
                      << input.source << " -> " << input.target << '\n';
            return 2;
        }
        graphEdges.push_back(graph.newEdge(source->second, target->second));
    }

    SugiyamaLayout layout;
    layout.setCrossMin(new BarycenterHeuristic());
    auto *hierarchy = new FastHierarchyLayout();
    hierarchy->layerDistance(layerDistance);
    hierarchy->nodeDistance(nodeDistance);
    layout.setLayout(hierarchy);
    layout.runs(4);
    if (config == "c") {
        layout.setRanking(new OptimalRanking());
        layout.setCrossMin(new GreedyInsertHeuristic());
    }
    layout.call(attributes);

    if (config == "s") {
        // 第一遍已得到自然层序；将层轴等距压成 6 层后，再让 OGDF 只优化层内顺序。
        std::vector<double> layerCoordinates;
        for (const auto &entry : nodesById)
            layerCoordinates.push_back(attributes.y(entry.second));
        std::sort(layerCoordinates.begin(), layerCoordinates.end(),
            std::greater<double>());
        layerCoordinates.erase(std::unique(layerCoordinates.begin(), layerCoordinates.end(),
            [](double a, double b) { return std::abs(a - b) < 0.5; }),
            layerCoordinates.end());

        std::map<node, int> presetRanks;
        for (const auto &entry : nodesById) {
            const double coordinate = attributes.y(entry.second);
            const auto found = std::find_if(layerCoordinates.begin(), layerCoordinates.end(),
                [coordinate](double value) { return std::abs(value - coordinate) < 0.5; });
            const int layerIndex = int(std::distance(layerCoordinates.begin(), found));
            presetRanks[entry.second] = layerIndex * kSqueezedLayers
                / int(layerCoordinates.size());
        }

        SugiyamaLayout squeezed;
        squeezed.setCrossMin(new BarycenterHeuristic());
        auto *squeezedHierarchy = new FastHierarchyLayout();
        squeezedHierarchy->layerDistance(layerDistance);
        squeezedHierarchy->nodeDistance(nodeDistance);
        squeezedHierarchy->fixedLayerDistance(true);
        squeezed.setLayout(squeezedHierarchy);
        squeezed.setRanking(new PresetRanking(std::move(presetRanks)));
        squeezed.permuteFirst(false);
        squeezed.runs(1);
        squeezed.call(attributes);
    }

    // OGDF 层级沿 +y、层内沿 +x。映射到屏幕：层轴→x（翻转 y 向上），
    // 层内轴→y。保留模块 150x96 的显示尺寸（不旋转矩形）；这是实验选定的
    // 轴映射，不是严格几何旋转，因此层间距按 OGDF 节点高度而不是显示宽度计算。
    for (const auto &entry : nodesById) {
        const node graphNode = entry.second;
        const double screenX = -attributes.y(graphNode);
        const double screenY = attributes.x(graphNode);
        attributes.x(graphNode) = screenX;
        attributes.y(graphNode) = screenY;
    }

    std::ofstream output(argv[2]);
    if (!output) {
        std::cerr << "无法写入输出: " << argv[2] << '\n';
        return 2;
    }
    output << std::setprecision(6);
    output << "{\"children\":[";
    bool first = true;
    for (const NodeInput &input : nodeInputs) {
        const node graphNode = nodesById.at(input.id);
        if (!first)
            output << ',';
        first = false;
        output << "{\"id\":\"" << input.id << "\",\"x\":"
               << attributes.x(graphNode) - attributes.width(graphNode) / 2.0
               << ",\"y\":" << attributes.y(graphNode) - attributes.height(graphNode) / 2.0
               << ",\"width\":" << attributes.width(graphNode)
               << ",\"height\":" << attributes.height(graphNode) << '}';
    }
    output << "],\"edges\":[";
    first = true;
    for (size_t edgeIndex = 0; edgeIndex < edgeInputs.size(); ++edgeIndex) {
        const EdgeInput &input = edgeInputs[edgeIndex];
        const std::vector<DPoint> points = clippedPath(graphEdges[edgeIndex], attributes);
        if (points.size() < 2) {
            std::cerr << "边 " << input.id << " 没有有效折线\n";
            return 2;
        }
        if (!first)
            output << ',';
        first = false;
        output << "{\"id\":\"" << input.id << "\",\"sections\":[{\"startPoint\":";
        writePoint(output, points.front());
        output << ",\"bendPoints\":[";
        for (size_t index = 1; index + 1 < points.size(); ++index) {
            if (index > 1)
                output << ',';
            writePoint(output, points[index]);
        }
        output << "],\"endPoint\":";
        writePoint(output, points.back());
        output << "}]}";
    }
    output << "]}";
    std::cout << "OGDF 布局完成\n";
    return 0;
}
