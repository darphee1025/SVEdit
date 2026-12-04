"""独立的正交通道路由器（实验用，不修改基线脚本）。

输入模块矩形和模块间边；输出满足以下约束的折线：
- 绕开模块；
- 端点法向引出 13px；
- 已有平行线边到边净距 >= 8px；
- 尽量少交叉。
"""

import bisect
import heapq
import math

LEAD = 13.0
LINE_GAP = 8.0
MIN_CENTER_GAP = 9.7
OBSTACLE_CLEAR = 4.0
TURN_COST = 12.0
CROSS_COST = 90.0
CONFLICT_COST = 100000.0


def face_candidates(block, target):
    target_x = min(max(target["x"] + target["w"] / 2.0,
                       block["x"] + 10.0), block["x"] + block["w"] - 10.0)
    target_y = min(max(target["y"] + target["h"] / 2.0,
                       block["y"] + 10.0), block["y"] + block["h"] - 10.0)
    source_x = block["x"] + block["w"] / 2.0
    source_y = block["y"] + block["h"] / 2.0
    dx = target["x"] + target["w"] / 2.0 - source_x
    dy = target["y"] + target["h"] / 2.0 - source_y
    result = []
    if abs(dx) >= abs(dy):
        result.append(((block["x"] + block["w"] + 6.0, target_y), (1.0, 0.0)))
        result.append(((block["x"] - 6.0, target_y), (-1.0, 0.0)))
    else:
        result.append(((target_x, block["y"] + block["h"] + 6.0), (0.0, 1.0)))
        result.append(((target_x, block["y"] - 6.0), (0.0, -1.0)))
    return result


def segments(points):
    return list(zip(points, points[1:]))


def simplify_path(points):
    compact = []
    for point in points:
        if not compact or math.hypot(point[0] - compact[-1][0],
                                    point[1] - compact[-1][1]) > 0.01:
            compact.append(point)
    if len(compact) < 3:
        return compact
    result = [compact[0]]
    for index in range(1, len(compact) - 1):
        a, b, c = result[-1], compact[index], compact[index + 1]
        collinear_x = abs(a[0] - b[0]) < 0.01 and abs(b[0] - c[0]) < 0.01
        collinear_y = abs(a[1] - b[1]) < 0.01 and abs(b[1] - c[1]) < 0.01
        if not collinear_x and not collinear_y:
            result.append(b)
    result.append(compact[-1])
    return result


def touches(first, second):
    return any(math.hypot(a[0] - b[0], a[1] - b[1]) <= 0.8
               for a in first for b in second)


def segment_relation(first, second):
    """返回 (是否平行净距冲突, 是否垂直交叉)。"""
    x1, y1 = first[0]
    x2, y2 = first[1]
    x3, y3 = second[0]
    x4, y4 = second[1]
    first_h = abs(y1 - y2) <= 0.01
    first_v = abs(x1 - x2) <= 0.01
    second_h = abs(y3 - y4) <= 0.01
    second_v = abs(x3 - x4) <= 0.01
    if first_h and second_h:
        overlap = min(max(x1, x2), max(x3, x4)) - max(min(x1, x2), min(x3, x4))
        if overlap > 0.8:
            gap = abs(y1 - y3)
            if gap < LINE_GAP + 1.7:
                return True, False
            if gap < MIN_CENTER_GAP and not touches(first, second):
                return True, False
    elif first_v and second_v:
        overlap = min(max(y1, y2), max(y3, y4)) - max(min(y1, y2), min(y3, y4))
        if overlap > 0.8:
            gap = abs(x1 - x3)
            if gap < LINE_GAP + 1.7:
                return True, False
            if gap < MIN_CENTER_GAP and not touches(first, second):
                return True, False
    elif first_h and second_v:
        if (min(x1, x2) < x3 < max(x1, x2)
                and min(y3, y4) < y1 < max(y3, y4)):
            return False, True
    elif first_v and second_h:
        if (min(y1, y2) < y3 < max(y1, y2)
                and min(x3, x4) < x1 < max(x3, x4)):
            return False, True
    return False, False


def title_bands(blocks):
    result = []
    for block in blocks:
        name = block.get("name", "")
        width = min(block["w"] - 8.0, max(24.0, len(name) * 8.0 + 6.0))
        result.append((block["x"] + block["w"] / 2.0 - width / 2.0,
                       block["y"] - 24.0, width, 24.0))
    return result


def direction_index(vector):
    if vector[0] > 0.5:
        return 0
    if vector[0] < -0.5:
        return 1
    if vector[1] > 0.5:
        return 2
    return 3


class SegmentIndex:
    """按坐标窗口筛选已用线段，保持与逐条 segment_relation 完全相同的代价。"""

    WINDOW = max(LINE_GAP + 1.7, MIN_CENTER_GAP) + 0.01

    def __init__(self, used):
        self.horizontal = []
        self.vertical = []
        for segment in used:
            (x1, y1), (x2, y2) = segment
            if abs(y1 - y2) <= 0.01:
                self.horizontal.append((y1, segment))
            elif abs(x1 - x2) <= 0.01:
                self.vertical.append((x1, segment))
        self.horizontal.sort(key=lambda item: item[0])
        self.vertical.sort(key=lambda item: item[0])
        self.horizontal_keys = [item[0] for item in self.horizontal]
        self.vertical_keys = [item[0] for item in self.vertical]

    def penalty(self, segment):
        (x1, y1), (x2, y2) = segment
        extra = 0.0
        if abs(y1 - y2) <= 0.01:
            low, high = sorted((x1, x2))
            left = bisect.bisect_left(self.horizontal_keys, y1 - self.WINDOW)
            right = bisect.bisect_right(self.horizontal_keys, y1 + self.WINDOW)
            for _, old in self.horizontal[left:right]:
                conflict, crossing = segment_relation(segment, old)
                if conflict:
                    extra += CONFLICT_COST
                if crossing:
                    extra += CROSS_COST
            left = bisect.bisect_left(self.vertical_keys, low)
            right = bisect.bisect_right(self.vertical_keys, high)
            for _, old in self.vertical[left:right]:
                conflict, crossing = segment_relation(segment, old)
                if conflict:
                    extra += CONFLICT_COST
                if crossing:
                    extra += CROSS_COST
        elif abs(x1 - x2) <= 0.01:
            low, high = sorted((y1, y2))
            left = bisect.bisect_left(self.vertical_keys, x1 - self.WINDOW)
            right = bisect.bisect_right(self.vertical_keys, x1 + self.WINDOW)
            for _, old in self.vertical[left:right]:
                conflict, crossing = segment_relation(segment, old)
                if conflict:
                    extra += CONFLICT_COST
                if crossing:
                    extra += CROSS_COST
            left = bisect.bisect_left(self.horizontal_keys, low)
            right = bisect.bisect_right(self.horizontal_keys, high)
            for _, old in self.horizontal[left:right]:
                conflict, crossing = segment_relation(segment, old)
                if conflict:
                    extra += CONFLICT_COST
                if crossing:
                    extra += CROSS_COST
        return extra


def route_astar(start, end, blocks, used, titles=(), start_normal=None,
                end_normal=None):
    obstacles = [(block["x"] - OBSTACLE_CLEAR, block["y"] - OBSTACLE_CLEAR,
                  block["w"] + 2 * OBSTACLE_CLEAR,
                  block["h"] + 2 * OBSTACLE_CLEAR)
                 for block in blocks]
    segment_index = SegmentIndex(used)
    offsets = (-90.0, -72.0, -56.0, -42.0, -30.0, -19.0, -6.0,
               6.0, 19.0, 32.0, 45.0, 60.0, 78.0)
    xs = {start[0], end[0]}
    ys = {start[1], end[1]}
    for block in blocks:
        for offset in offsets:
            xs.add(block["x"] + offset)
            xs.add(block["x"] + block["w"] + offset)
            ys.add(block["y"] + offset)
            ys.add(block["y"] + block["h"] + offset)
        xs.add(block["x"] + block["w"] / 2.0)
        ys.add(block["y"] + block["h"] / 2.0)
    xs = sorted(xs)
    ys = sorted(ys)

    def inside(point):
        return any(left + 0.01 < point[0] < left + width - 0.01
                   and top + 0.01 < point[1] < top + height - 0.01
                   for left, top, width, height in obstacles)

    def segment_blocked(a, b):
        for left, top, width, height in obstacles:
            if abs(a[1] - b[1]) <= 0.01:
                if top + 0.01 < a[1] < top + height - 0.01:
                    lo, hi = sorted((a[0], b[0]))
                    if hi > left + 0.01 and lo < left + width - 0.01:
                        return True
            elif abs(a[0] - b[0]) <= 0.01:
                if left + 0.01 < a[0] < left + width - 0.01:
                    lo, hi = sorted((a[1], b[1]))
                    if hi > top + 0.01 and lo < top + height - 0.01:
                        return True
        return False

    if inside(start) or inside(end):
        return None
    x_index = {value: index for index, value in enumerate(xs)}
    y_index = {value: index for index, value in enumerate(ys)}
    start_node = (x_index[start[0]], y_index[start[1]])
    end_node = (x_index[end[0]], y_index[end[1]])
    directions = ((1, 0), (-1, 0), (0, 1), (0, -1))
    best = {(start_node, 4): 0.0}
    previous = {}
    queue = [(0.0, 0.0, start_node, 4)]
    while queue:
        _, cost, node, direction = heapq.heappop(queue)
        state = (node, direction)
        if cost > best.get(state, math.inf) + 0.01:
            continue
        if node == end_node:
            if (end_normal is not None
                    and direction != direction_index((-end_normal[0], -end_normal[1]))):
                continue
            result = []
            current = state
            while current in previous:
                result.append((xs[current[0][0]], ys[current[0][1]]))
                current = previous[current]
            result.append(start)
            result.reverse()
            return result
        for new_direction, (dx, dy) in enumerate(directions):
            if start_normal is not None:
                move_dot = dx * start_normal[0] + dy * start_normal[1]
                current = (xs[node[0]], ys[node[1]])
                outward = ((current[0] - start[0]) * start_normal[0]
                           + (current[1] - start[1]) * start_normal[1])
                if outward < 2.0 * LEAD and move_dot < -0.5:
                    continue
            next_node = (node[0] + dx, node[1] + dy)
            if not (0 <= next_node[0] < len(xs) and 0 <= next_node[1] < len(ys)):
                continue
            a = (xs[node[0]], ys[node[1]])
            b = (xs[next_node[0]], ys[next_node[1]])
            if inside(b) or segment_blocked(a, b):
                continue
            segment = (a, b)
            extra = segment_index.penalty(segment)
            for title in titles:
                if (min(a[0], b[0]) < title[0] + title[2]
                        and max(a[0], b[0]) > title[0]
                        and min(a[1], b[1]) < title[1] + title[3]
                        and max(a[1], b[1]) > title[1]):
                    extra += 800.0
            if direction not in (4, new_direction):
                extra += TURN_COST
            new_cost = cost + abs(b[0] - a[0]) + abs(b[1] - a[1]) + extra
            new_state = (next_node, new_direction)
            if new_cost + 0.01 >= best.get(new_state, math.inf):
                continue
            best[new_state] = new_cost
            previous[new_state] = state
            heapq.heappush(queue, (
                new_cost + abs(b[0] - end[0]) + abs(b[1] - end[1]),
                new_cost, next_node, new_direction))
    return None


def path_cost(path, used):
    conflicts = 0
    crossings = 0
    for segment in segments(path):
        for old in used:
            conflict, crossing = segment_relation(segment, old)
            conflicts += 1 if conflict else 0
            crossings += 1 if crossing else 0
    return conflicts, crossings, sum(
        abs(b[0] - a[0]) + abs(b[1] - a[1]) for a, b in segments(path))


def route_edge(source, target, blocks, used, titles=()):
    best = None
    best_score = None
    for start, start_normal in face_candidates(source, target):
        for end, end_normal in face_candidates(target, source):
            start_escape = (start[0] + start_normal[0] * LEAD,
                            start[1] + start_normal[1] * LEAD)
            end_escape = (end[0] + end_normal[0] * LEAD,
                          end[1] + end_normal[1] * LEAD)
            inner = route_astar(start_escape, end_escape, blocks, used, titles,
                                start_normal, end_normal)
            if inner is None:
                continue
            path = [start, start_escape] + inner[1:-1] + [end_escape, end]
            deduplicated = [path[0]]
            for point in path[1:]:
                if point != deduplicated[-1]:
                    deduplicated.append(point)
            path = deduplicated
            conflicts, crossings, length = path_cost(path, used)
            score = (conflicts, crossings, length)
            if best_score is None or score < best_score:
                best = path
                best_score = score
    return best


def allocate_endpoints(blocks, bundles):
    """按模块面分配唯一端口槽位，避免多条线共用同一点。"""
    requests = {}
    for index, bundle in enumerate(bundles):
        edge_id = f"m{index}"
        for side, block_key, other_key in ((0, "from", "to"), (1, "to", "from")):
            block = next(item for item in blocks if item["id"] == bundle[block_key])
            other = next(item for item in blocks if item["id"] == bundle[other_key])
            dx = other["x"] + other["w"] / 2.0 - (block["x"] + block["w"] / 2.0)
            dy = other["y"] + other["h"] / 2.0 - (block["y"] + block["h"] / 2.0)
            if abs(dx) >= abs(dy):
                face = "E" if dx >= 0 else "W"
                along = min(max(other["y"] + other["h"] / 2.0,
                                block["y"] + 10.0),
                            block["y"] + block["h"] - 10.0)
            elif dy >= 0:
                face = "S"
                along = min(max(other["x"] + other["w"] / 2.0,
                                block["x"] + 10.0),
                            block["x"] + block["w"] - 10.0)
            else:
                # 顶面会穿过标题带，改用朝向目标的侧面。
                face = "E" if dx >= 0 else "W"
                along = min(max(other["y"] + other["h"] / 2.0,
                                block["y"] + 10.0),
                            block["y"] + block["h"] - 10.0)
            requests.setdefault((block["id"], face), []).append(
                (edge_id, side, along))

    endpoints = {}
    gap = MIN_CENTER_GAP + 1.5
    for (block_id, face), items in requests.items():
        block = next(item for item in blocks if item["id"] == block_id)
        low = block["x"] + 10.0 if face in ("N", "S") else block["y"] + 10.0
        high = (block["x"] + block["w"] - 10.0 if face in ("N", "S")
                else block["y"] + block["h"] - 10.0)
        items.sort(key=lambda item: (item[2], item[0], item[1]))
        if len(items) > 1:
            step = min(gap, (high - low) / (len(items) - 1))
        else:
            step = 0.0
        center = (low + high) / 2.0
        start = center - (len(items) - 1) * step / 2.0
        start = min(max(start, low), high - (len(items) - 1) * step)
        for index, (edge_id, side, _) in enumerate(items):
            along = start + index * step
            if face == "W":
                point = (block["x"] - 6.0, along)
                normal = (-1.0, 0.0)
            elif face == "E":
                point = (block["x"] + block["w"] + 6.0, along)
                normal = (1.0, 0.0)
            elif face == "N":
                point = (along, block["y"] - 6.0)
                normal = (0.0, -1.0)
            else:
                point = (along, block["y"] + block["h"] + 6.0)
                normal = (0.0, 1.0)
            endpoints.setdefault(edge_id, [None, None])[side] = (point, normal)
    return endpoints


def route_fixed(start, start_normal, end, end_normal, blocks, used, titles):
    start_escape = (start[0] + start_normal[0] * LEAD,
                    start[1] + start_normal[1] * LEAD)
    end_escape = (end[0] + end_normal[0] * LEAD,
                  end[1] + end_normal[1] * LEAD)
    inner = route_astar(start_escape, end_escape, blocks, used, titles,
                        start_normal, end_normal)
    if inner is None:
        return None
    path = [start, start_escape] + inner[1:-1] + [end_escape, end]
    result = [path[0]]
    for point in path[1:]:
        if point != result[-1]:
            result.append(point)
    return result


def route_graph(blocks, bundles):
    block_by_id = {block["id"]: block for block in blocks}
    endpoints = allocate_endpoints(blocks, bundles)
    titles = title_bands(blocks)
    entries = list(enumerate(bundles))
    entries.sort(
        key=lambda item: -(
            abs(block_by_id[item[1]["from"]]["x"]
                - block_by_id[item[1]["to"]]["x"])
            + abs(block_by_id[item[1]["from"]]["y"]
                  - block_by_id[item[1]["to"]]["y"])
        ))
    paths = {}
    used = []
    for index, bundle in entries:
        edge_id = f"m{index}"
        start, start_normal = endpoints[edge_id][0]
        end, end_normal = endpoints[edge_id][1]
        path = route_fixed(start, start_normal, end, end_normal, blocks, used, titles)
        if path is None:
            path = route_edge(block_by_id[bundle["from"]],
                              block_by_id[bundle["to"]], blocks, used, titles)
        if path is None:
            raise RuntimeError(f"边 {edge_id} 无法找到正交路径")
        paths[edge_id] = path
        used.extend(segments(path))

    # 局部回炉：用“其它所有线”作为障碍，重试仍有 A11 冲突的边。
    for _pass in range(3):
        changed = False
        for edge_id in list(paths):
            current = paths[edge_id]
            other_used = [segment for other_id, points in paths.items()
                          if other_id != edge_id for segment in segments(points)]
            current_cost = path_cost(current, other_used)
            if current_cost[0] == 0:
                continue
            start, start_normal = endpoints[edge_id][0]
            end, end_normal = endpoints[edge_id][1]
            candidate = route_fixed(start, start_normal, end, end_normal,
                                    blocks, other_used, titles)
            if candidate is None:
                continue
            candidate_cost = path_cost(candidate, other_used)
            if (candidate_cost[0] < current_cost[0]
                    and candidate_cost[1] <= current_cost[1]):
                paths[edge_id] = candidate
                changed = True
        if not changed:
            break
    endpoint_blocks = {
        f"m{index}": (block_by_id[bundle["from"]], block_by_id[bundle["to"]])
        for index, bundle in enumerate(bundles)
    }
    return paths, endpoint_blocks