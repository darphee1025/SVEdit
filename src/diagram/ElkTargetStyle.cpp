#include "diagram/ElkTargetStyle.h"

#include <QHash>
#include <QPainterPath>
#include <QPainterPathStroker>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace svedit::diagram {

namespace {

// ===== 规格常量（与 docs/模块图目标风格规格.md §1 一致；勿在他处硬编码） =====
constexpr qreal kBarLen = 28.0;
constexpr qreal kBarT = 8.0;
constexpr qreal kSqHalf = 3.0;
constexpr qreal kSqSize = 6.0;
constexpr qreal kGapMin = 20.0;
constexpr qreal kTitleH = 24.0;
constexpr qreal kCornerR = 11.0;
constexpr qreal kSegHalfW = 1.6;   // seg_rect 半宽（含线宽余量）
constexpr qreal kMl = 90.0, kMt = 130.0, kMr = 90.0, kMb = 90.0;   // 就近侧判定余量
const qreal kGapsPref[] = {60.0, 44.0, 32.0, 20.0, 72.0, 84.0};
const qreal kDas[] = {0.0, -10.0, 10.0, -20.0, 20.0, -30.0, 30.0,
	-40.0, 40.0, -50.0, 50.0, -60.0, 60.0, -64.0, 64.0};
/// 全档位 = 首选档 + 22..90 细扫描（下限受 kGapMin 约束）。
QVector<qreal> allGaps() {
	QVector<qreal> gaps;
	for (qreal g : kGapsPref)
		gaps.append(g);
	for (int v = 22; v <= 90; v += 2) {
		const qreal g = v;
		if (!gaps.contains(g))
			gaps.append(g);
	}
	return gaps;
}
const QColor kPalette[] = {QColor(0xd2, 0x69, 0x1e), QColor(0xc9, 0x9a, 0x2e),
	QColor(0xb5, 0x53, 0x3c), QColor(0x8a, 0x63, 0xc9), QColor(0x3f, 0x9d, 0x8f),
	QColor(0x6f, 0x8f, 0x3f), QColor(0xc0, 0x5a, 0x9a), QColor(0x4a, 0x7a, 0xb5),
	QColor(0xb0, 0x5a, 0x9a)};

// 侧别：0=Left 1=Top 2=Right 3=Bottom（就近判定按此顺序破平局）
enum Side { SideLeft, SideTop, SideRight, SideBottom };

struct RectR {
	qreal x = 0, y = 0, w = 0, h = 0;
};

bool rectsHit(const RectR &a, const RectR &b, qreal pad) {
	return a.x - pad < b.x + b.w + pad && a.x + a.w + pad > b.x &&
		a.y - pad < b.y + b.h + pad && a.y + a.h + pad > b.y;
}

bool rectsHit(const QRectF &a, const QRectF &b, qreal pad) {
	return rectsHit(RectR{a.x(), a.y(), a.width(), a.height()},
		RectR{b.x(), b.y(), b.width(), b.height()}, pad);
}

RectR segRect(const QPointF &p1, const QPointF &p2, qreal w = kSegHalfW) {
	return RectR{std::min(p1.x(), p2.x()) - w / 2, std::min(p1.y(), p2.y()) - w / 2,
		std::abs(p2.x() - p1.x()) + w, std::abs(p2.y() - p1.y()) + w};
}

qreal segDist(const QPointF &a, const QPointF &b) {
	const qreal dx = a.x() - b.x(), dy = a.y() - b.y();
	return std::sqrt(dx * dx + dy * dy);
}

/// 折线清理：掐头去尾删除 < minSeg 的短段（ELK 端口处的小碎段）。
QVector<QPointF> cleanupPath(const QVector<QPointF> &raw, qreal minSeg = 9.0) {
	QVector<QPointF> pts = raw;
	while (pts.size() >= 3 && segDist(pts.at(pts.size() - 2), pts.last()) < minSeg)
		pts.remove(pts.size() - 2);
	while (pts.size() >= 3 && segDist(pts.at(0), pts.at(1)) < minSeg)
		pts.remove(1);
	return pts;
}

Side nearestSide(const QRectF &b, const QRectF &canvas) {
	const qreal cx = b.center().x(), cy = b.center().y();
	const qreal d[4] = {cx - canvas.left(), cy - canvas.top(),
		canvas.right() - cx, canvas.bottom() - cy};
	Side best = SideLeft;
	for (int s = 0; s < 4; ++s) {
		if (d[s] < d[best] - 0.001)
			best = static_cast<Side>(s);
	}
	return best;
}

/// 点 p 贴着 blk 的哪个面（0=W 1=N 2=E 3=S）。
int faceOf(const QRectF &blk, const QPointF &p) {
	const qreal d[4] = {std::abs(p.x() - blk.left()), std::abs(p.y() - blk.top()),
		std::abs(p.x() - blk.right()), std::abs(p.y() - blk.bottom())};
	int best = 0;
	for (int f = 1; f < 4; ++f) {
		if (d[f] < d[best] - 0.001)
			best = f;
	}
	return best;
}

/// 面上 along 处的方块中心：W/E 面 along 为 y，N/S 面 along 为 x。
QPointF sqOnFace(const QRectF &blk, int face, qreal along) {
	switch (face) {
	case 0: return QPointF(blk.left() - kSqHalf, along);
	case 1: return QPointF(along, blk.top() - kSqHalf);
	case 2: return QPointF(blk.right() + kSqHalf, along);
	default: return QPointF(along, blk.bottom() + kSqHalf);
	}
}

/// 方块外缘上的接点（线端）。
QPointF sqOuter(const QPointF &c, int face) {
	switch (face) {
	case 0: return QPointF(c.x() - kSqHalf, c.y());
	case 1: return QPointF(c.x(), c.y() - kSqHalf);
	case 2: return QPointF(c.x() + kSqHalf, c.y());
	default: return QPointF(c.x(), c.y() + kSqHalf);
	}
}

struct BarRectOut {
	RectR rect;
};

/// 条矩形：近缘对齐 face+sgn*g（Top/Left 向负向延伸条厚，Bottom/Right 向正向）。
RectR barRect(bool hor, bool neg, qreal face, qreal along, qreal g) {
	const qreal nearEdge = face + (neg ? -g : g);
	if (hor)
		return RectR{along - kBarLen / 2, neg ? nearEdge - kBarT : nearEdge, kBarLen, kBarT};
	return RectR{neg ? nearEdge - kBarT : nearEdge, along - kBarLen / 2, kBarT, kBarLen};
}

/// 该方向 IO 线的矩形化线段（面外 6px → 条近缘 g 处）。
RectR segFor(bool hor, bool neg, qreal face, qreal aj, qreal g) {
	const qreal a = face + (neg ? -6.0 : 6.0);
	const qreal b = face + (neg ? -g : g);
	if (hor)
		return RectR{aj - 1.5, std::min(a, b), 3.0, std::abs(g - 6.0)};
	return RectR{std::min(a, b), aj - 1.5, std::abs(g - 6.0), 3.0};
}

} // namespace

QPainterPath elkStyleRoundedPath(const QVector<QPointF> &points, qreal radius) {
	QPainterPath path;
	if (points.isEmpty())
		return path;
	path.moveTo(points.first());
	if (points.size() < 2)
		return path;
	for (int i = 1; i + 1 < points.size(); ++i) {
		const QPointF &p0 = points.at(i - 1);
		const QPointF &p1 = points.at(i);
		const QPointF &p2 = points.at(i + 1);
		const qreal l1 = segDist(p0, p1), l2 = segDist(p1, p2);
		if (l1 < 0.01 || l2 < 0.01)
			continue;
		const qreal rr = std::min(radius, std::min(l1 / 2, l2 / 2));
		const QPointF a = p1 - (p1 - p0) / l1 * rr;
		const QPointF b = p1 + (p2 - p1) / l2 * rr;
		path.lineTo(a);
		path.quadTo(p1, b);
	}
	path.lineTo(points.last());
	return path;
}

ElkTargetStyleResult elkTargetStyleLayout(const QVector<ElkStyleBlock> &blocks,
	const QVector<ElkStyleEdge> &edges, bool titlesBelow, bool titleInside) {
	ElkTargetStyleResult out;

	// ---- 画布参考框（就近侧判定用；仅取块体外接 + 规格 §1 余量） ----
	QRectF content;
	for (const ElkStyleBlock &b : blocks) {
		if (content.isNull())
			content = b.rect;
		else
			content = content.united(b.rect);
	}
	if (content.isNull())
		return out;
	const QRectF canvas(content.left() - kMl, content.top() - kMt,
		content.width() + kMl + kMr, content.height() + kMt + kMb);

	// ---- 标题带（块顶向上 24px × 估算文字宽） ----
	QVector<RectR> titleBands;
	if (!titleInside) for (const ElkStyleBlock &b : blocks) {
		// 标题带宽 = 实际绘制宽（绘制侧缩放封顶：块宽+30）；无实测值时按宽字体
		// 保守估算，避让宁宽勿窄。标题位置：默认块上方，可设置块下方。
		const qreal drawn = b.titleWidth > 0
			? b.titleWidth : b.title.size() * 9.5 + 8.0;
		const qreal tw = std::min(b.rect.width() + 30.0,
			std::max(24.0, drawn));
		titleBands.append(RectR{b.rect.center().x() - tw / 2,
			titlesBelow ? b.rect.bottom() : b.rect.top() - kTitleH, tw, kTitleH});
	}

	// ---- ① 毫米线几何：附着面按 ELK 原始端点方向感知，端点替换为方块外缘 ----
	struct MmLine {
		int edgeIndex;
		QVector<QPointF> pts;
		QColor color;
	};
	QVector<MmLine> mmLines;
	struct OwnedSquare {
		QPointF center;
		int edgeIndex = -1;
		int block = -1;
	};
	QVector<OwnedSquare> squares;
	QHash<int, QColor> srcColor;
	int srcN = 0;
	// 同一位置只留一个方块（多条网络共用一个端口方块），归属取第一次登记者。
	const auto addSquare = [&squares](const QPointF &c, int edgeIndex, int block) {
		for (const OwnedSquare &s : squares) {
			if (segDist(s.center, c) < 0.01)
				return;
		}
		squares.append(OwnedSquare{c, edgeIndex, block});
	};
	for (const ElkStyleEdge &e : edges) {
		if (e.boundary || e.raw.size() < 2)
			continue;
		const ElkStyleBlock *bf = nullptr;
		const ElkStyleBlock *bt = nullptr;
		for (const ElkStyleBlock &b : blocks) {
			if (b.index == e.fromBlock)
				bf = &b;
			if (b.index == e.toBlock)
				bt = &b;
		}
		if (!bf || !bt)
			continue;
		if (!srcColor.contains(e.fromBlock))
			srcColor.insert(e.fromBlock, kPalette[srcN++ % 9]);
		const int fs = faceOf(bf->rect, e.raw.first());
		const int ft = faceOf(bt->rect, e.raw.last());
		const QPointF cS = sqOnFace(bf->rect, fs,
			(fs == 0 || fs == 2) ? e.raw.first().y() : e.raw.first().x());
		const QPointF cT = sqOnFace(bt->rect, ft,
			(ft == 0 || ft == 2) ? e.raw.last().y() : e.raw.last().x());
		addSquare(cS, e.index, e.fromBlock);
		addSquare(cT, e.index, e.toBlock);
		MmLine line;
		line.edgeIndex = e.index;
		line.color = srcColor.value(e.fromBlock);
		line.pts = cleanupPath(e.raw);
		if (line.pts.size() < 2)
			continue;
		line.pts.first() = sqOuter(cS, fs);
		line.pts.last() = sqOuter(cT, ft);
		mmLines.append(line);
	}

	// ---- ② 条避障放置：障碍 = 块体 + 毫米线段 + 方块 ----
	QVector<RectR> obstacles;
	for (const ElkStyleBlock &b : blocks)
		obstacles.append(RectR{b.rect.x(), b.rect.y(), b.rect.width(), b.rect.height()});
	for (const MmLine &l : mmLines) {
		for (int i = 0; i + 1 < l.pts.size(); ++i)
			obstacles.append(segRect(l.pts.at(i), l.pts.at(i + 1)));
	}
	for (const OwnedSquare &sq : squares) {
		const QPointF &c = sq.center;
		obstacles.append(RectR{c.x() - kSqHalf, c.y() - kSqHalf, kSqSize, kSqSize});
	}

	// 束归属：block → 方向 → 边列表；块尺寸/就近侧用于锚点分配。
	struct BundleGroup {
		int block = -1;
		bool input = true;
		QVector<int> edges;   // ElkStyleEdge 下标
	};
	QVector<BundleGroup> groups;
	for (int ei = 0; ei < edges.size(); ++ei) {
		const ElkStyleEdge &e = edges.at(ei);
		if (!e.boundary)
			continue;
		const int block = e.fromBlock >= 0 ? e.fromBlock : e.toBlock;
		const bool input = e.fromBlock < 0;   // 顶层→块 = 输入
		bool merged = false;
		for (BundleGroup &g : groups) {
			if (g.block == block && g.input == input) {
				g.edges.append(ei);
				merged = true;
				break;
			}
		}
		if (!merged)
			groups.append(BundleGroup{block, input, {ei}});
	}

	const auto findBlock = [&blocks](int index) -> const ElkStyleBlock * {
		for (const ElkStyleBlock &b : blocks) {
			if (b.index == index)
				return &b;
		}
		return nullptr;
	};

	struct PlacedBar {
		int block;
		bool input;
		Side side;
		qreal gap;
		qreal along;      // 条中心（Z 形时为角外 B）
		bool z = false;
		qreal zA = 0, zD1 = 0;
		RectR rect;
	};
	QVector<PlacedBar> placedBars;
	QStringList warnings;

	// 处理顺序按块位（自上而下、自左而右），与 mock 一致保证等价。
	QVector<int> order;
	for (int gi = 0; gi < groups.size(); ++gi)
		order.append(gi);
	std::sort(order.begin(), order.end(), [&](int a, int b) {
		const QRectF &ra = findBlock(groups.at(a).block)->rect;
		const QRectF &rb = findBlock(groups.at(b).block)->rect;
		if (std::abs(ra.top() - rb.top()) > 0.01)
			return ra.top() < rb.top();
		return ra.left() < rb.left();
	});

	for (int gi : order) {
		BundleGroup &group = groups[gi];
		const ElkStyleBlock *blk = findBlock(group.block);
		if (!blk)
			continue;
		// 同块既有输入又有输出时锚点 0.25/0.75 分离。
		bool hasOther = false;
		for (const BundleGroup &o : groups) {
			if (o.block == group.block && o.input != group.input && !o.edges.isEmpty())
				hasOther = true;
		}
		const qreal anchor = hasOther ? (group.input ? 0.25 : 0.75) : 0.5;

		struct SideInfo {
			Side side;
			bool hor;
			bool neg;
			qreal face;
			qreal lo, hi;   // along 范围（面内缩 10）
			QHash<int, QPair<qreal, qreal>> base;   // edge idx → (base, off)
			qreal along0;
		};
		QVector<SideInfo> sideInfos;
		const Side near = nearestSide(blk->rect, canvas);
		for (int s = 0; s < 4; ++s) {
			const Side side = static_cast<Side>((int(near) + s) % 4);
			SideInfo si;
			si.side = side;
			si.hor = side == SideTop || side == SideBottom;
			si.neg = side == SideTop || side == SideLeft;
			si.face = side == SideTop ? blk->rect.top()
				: side == SideBottom ? blk->rect.bottom()
				: side == SideLeft ? blk->rect.left() : blk->rect.right();
			const qreal sideLen = si.hor ? blk->rect.width() : blk->rect.height();
			si.lo = (si.hor ? blk->rect.left() : blk->rect.top()) + 10.0;
			si.hi = (si.hor ? blk->rect.right() : blk->rect.bottom()) - 10.0;
			for (int ei : group.edges) {
				const int n = group.edges.size();
				const int j = int(std::find(group.edges.begin(), group.edges.end(), ei)
					- group.edges.begin());
				const qreal off = (j - (n - 1) / 2.0)
					* std::min(9.0, (kBarLen - 8.0) / std::max(1, n));
				const qreal frac = std::clamp(anchor + off / sideLen, 0.03, 0.97);
				const qreal base = sideLen * frac
					+ (si.hor ? blk->rect.left() : blk->rect.top());
				si.base.insert(ei, {base, off});
			}
			si.along0 = si.base.value(group.edges.first()).first;
			sideInfos.append(si);
		}

		const auto sqClear = [&](const QVector<RectR> &obs, const SideInfo &si,
			qreal da) {
			const int face = si.side == SideLeft ? 0
				: si.side == SideTop ? 1 : si.side == SideRight ? 2 : 3;
			const QPointF c = sqOnFace(blk->rect, face, si.along0 + da);
			const RectR sr{c.x() - kSqHalf, c.y() - kSqHalf, kSqSize, kSqSize};
			for (int i = int(blocks.size()); i < obs.size(); ++i) {
				if (rectsHit(sr, obs.at(i), 0))
					return false;
			}
			return true;
		};
		const auto segsClear = [&](const QVector<RectR> &obs, const SideInfo &si,
			qreal da, qreal g) {
			for (int ei : group.edges) {
				const qreal aj = si.base.value(ei).first + da;
				const RectR seg = segFor(si.hor, si.neg, si.face, aj, g);
				for (const RectR &o : obs) {
					if (rectsHit(seg, o, 0))
						return false;
				}
			}
			return true;
		};
		// Tier-1 直排：先含标题带硬避让，无解放宽。
		// 与 mock 参照严格等价：候选只查条矩形与线段，方块碰撞不作为拒绝理由
		//（mock pass-A 亦不查；方块关系由断言层观察）。
		QVector<RectR> t1Hard = obstacles;
		for (const RectR &tb : titleBands)
			t1Hard.append(tb);
		QVector<RectR> t2Obs = t1Hard;
		const QVector<qreal> gaps = allGaps();
		PlacedBar chosen;
		bool found = false;
		for (int pass = 0; pass < 2 && !found; ++pass) {
			const QVector<RectR> &obs = pass == 0 ? t1Hard : obstacles;
			for (const SideInfo &si : sideInfos) {
				for (qreal da : kDas) {
					if (si.along0 + da < si.lo || si.along0 + da > si.hi)
						continue;
					for (qreal g : gaps) {
						const RectR br = barRect(si.hor, si.neg, si.face,
							si.along0 + da, g);
						bool bad = false;
						for (const RectR &o : obs) {
							if (rectsHit(br, o, 2)) {
								bad = true;
								break;
							}
						}
						if (!bad && !segsClear(obs, si, da, g))
							bad = true;
						if (!bad && pass == 0 && !sqClear(obs, si, da))
							bad = true;
						if (!bad) {
							chosen = PlacedBar{group.block, group.input, si.side, g,
								si.along0 + da, false, 0, 0, br};
							found = true;
							break;
						}
					}
					if (found)
						break;
				}
				if (found)
					break;
			}
		}

		// Tier-2 角部逃逸（仅单线束）：条越出面端贴角，线走面旁 9px 近车道。
		if (!found && group.edges.size() == 1) {
			const qreal d1 = 9.0, g = kGapMin;
			const int ei = group.edges.first();
			for (const SideInfo &si : sideInfos) {
				const qreal faceLo = si.hor ? blk->rect.left() : blk->rect.top();
				const qreal faceHi = si.hor ? blk->rect.right() : blk->rect.bottom();
				const qreal base = si.base.value(ei).first;
				for (qreal da : kDas) {
					const qreal A = base + da;
					if (A < si.lo || A > si.hi)
						continue;
					for (qreal B : {faceLo - 14.0, faceHi + 14.0,
							faceLo - 34.0, faceHi + 34.0}) {
						const RectR br = barRect(si.hor, si.neg, si.face, B, g);
						bool bad = false;
						for (const RectR &o : t2Obs) {
							if (rectsHit(br, o, 2)) {
								bad = true;
								break;
							}
						}
						if (bad)
							continue;
						// 方块 + 3 段 Z 走线逐段校验（障碍含标题带）。
						const int face = si.side == SideLeft ? 0
							: si.side == SideTop ? 1 : si.side == SideRight ? 2 : 3;
						QVector<QPointF> pl;
						if (si.hor)
							pl = {{A, si.face + (si.neg ? -6.0 : 6.0)},
								{A, si.face + (si.neg ? -d1 : d1)},
								{B, si.face + (si.neg ? -d1 : d1)},
								{B, si.face + (si.neg ? -g : g)}};
						else
							pl = {{si.face + (si.neg ? -6.0 : 6.0), A},
								{si.face + (si.neg ? -d1 : d1), A},
								{si.face + (si.neg ? -d1 : d1), B},
								{si.face + (si.neg ? -g : g), B}};
						for (int k = 0; k + 1 < pl.size() && !bad; ++k) {
							const RectR sr = segRect(pl.at(k), pl.at(k + 1));
							for (const RectR &o : t2Obs) {
								if (rectsHit(sr, o, 0)) {
									bad = true;
									break;
								}
							}
						}
						const QPointF sc = sqOnFace(blk->rect, face, A);
						if (!bad) {
							const RectR sqr{sc.x() - kSqHalf, sc.y() - kSqHalf,
								kSqSize, kSqSize};
							for (int i = int(blocks.size()); i < obstacles.size() && !bad;
								++i) {
								if (rectsHit(sqr, obstacles.at(i), 0.5))
									bad = true;
							}
						}
						if (!bad) {
							chosen = PlacedBar{group.block, group.input, si.side, g, B,
								true, A, d1, br};
							found = true;
							break;
						}
					}
					if (found)
						break;
				}
				if (found)
					break;
			}
		}

		// 兜底：全候选最小穿越（块 10/方块 5/条 5/毫米线 1）——规格要求发布图不触发。
		if (!found) {
			qreal bestCost = std::numeric_limits<qreal>::max();
			PlacedBar best;
			bool haveBest = false;
			for (const SideInfo &si : sideInfos) {
				for (qreal da : kDas) {
					if (si.along0 + da < si.lo || si.along0 + da > si.hi)
						continue;
					for (qreal gap : gaps) {
						qreal cost = 0;
						const RectR br = barRect(si.hor, si.neg, si.face,
							si.along0 + da, gap);
						for (int i = 0; i < obstacles.size(); ++i) {
							if (!rectsHit(br, obstacles.at(i), 2))
								continue;
							cost += i < int(blocks.size()) ? 10 : 5;
						}
						for (int ei : group.edges) {
							const RectR seg = segFor(si.hor, si.neg, si.face,
								si.base.value(ei).first + da, gap);
							for (const RectR &o : obstacles) {
								if (rectsHit(seg, o, 2))
									cost += 1;
							}
						}
						if (cost < bestCost) {
							bestCost = cost;
							best = PlacedBar{group.block, group.input, si.side, gap,
								si.along0 + da, false, 0, 0, br};
							haveBest = true;
						}
					}
				}
			}
			if (haveBest) {
				chosen = best;
				found = true;
				warnings.append(QStringLiteral("⚠ 兜底 块%1 %2 代价 %3")
					.arg(group.block)
					.arg(group.input ? QStringLiteral("入") : QStringLiteral("出"))
					.arg(bestCost));
			}
		}
		if (!found)
			continue;

		placedBars.append(chosen);
		obstacles.append(chosen.rect);
		// 该方向每根 IO 线的线段矩形入障碍（后续条避让）。
		const SideInfo *siChosen = nullptr;
		for (const SideInfo &si : sideInfos) {
			if (si.side == chosen.side) {
				siChosen = &si;
				break;
			}
		}
		if (siChosen && !chosen.z) {
			for (int ei : group.edges) {
				const qreal aj = siChosen->base.value(ei).first
					+ (chosen.along - siChosen->along0);
				obstacles.append(segFor(siChosen->hor, siChosen->neg,
					siChosen->face, aj, chosen.gap));
			}
		}

		// ---- ③ IO 线几何：条近缘 ↔ 方块外缘，正交（Z 形 3 段） ----
		const int face = chosen.side == SideLeft ? 0
			: chosen.side == SideTop ? 1 : chosen.side == SideRight ? 2 : 3;
		const qreal g = chosen.gap;
		for (int ei : group.edges) {
			const ElkStyleEdge &e = edges.at(ei);
			const qreal base = siChosen ? siChosen->base.value(ei).first : 0.0;
			const qreal da = chosen.z ? 0.0
				: (siChosen ? chosen.along - siChosen->along0 : 0.0);
			const qreal along = base + da;
			const QPointF c = sqOnFace(blk->rect, face, along);
			addSquare(c, e.index, blk->index);
			ElkStyleLine line;
			line.edgeIndex = e.index;
			line.boundary = true;
			line.input = group.input;
			line.color = group.input ? elkStyleInputColor() : elkStyleOutputColor();
			if (chosen.z) {
				const QPointF &A = QPointF(chosen.zA, 0);
				Q_UNUSED(A);
				QVector<QPointF> pl;
				if (siChosen->hor)
					pl = {{along, siChosen->face + (siChosen->neg ? -6.0 : 6.0)},
						{along, siChosen->face + (siChosen->neg ? -chosen.zD1 : chosen.zD1)},
						{chosen.along, siChosen->face + (siChosen->neg ? -chosen.zD1 : chosen.zD1)},
						{chosen.along, siChosen->face + (siChosen->neg ? -g : g)}};
				else
					pl = {{siChosen->face + (siChosen->neg ? -6.0 : 6.0), along},
						{siChosen->face + (siChosen->neg ? -chosen.zD1 : chosen.zD1), along},
						{siChosen->face + (siChosen->neg ? -chosen.zD1 : chosen.zD1), chosen.along},
						{siChosen->face + (siChosen->neg ? -g : g), chosen.along}};
				if (group.input)
					std::reverse(pl.begin(), pl.end());
				line.pts = pl;
			} else {
				QPointF be;
				if (chosen.side == SideTop)
					be = QPointF(along, blk->rect.top() - g);
				else if (chosen.side == SideBottom)
					be = QPointF(along, blk->rect.bottom() + g);
				else if (chosen.side == SideLeft)
					be = QPointF(blk->rect.left() - g, along);
				else
					be = QPointF(blk->rect.right() + g, along);
				const QPointF so = sqOuter(c, face);
				line.pts = group.input ? QVector<QPointF>{be, so}
					: QVector<QPointF>{so, be};
			}
			out.lines.append(line);
		}
	}

	for (const MmLine &l : mmLines) {
		ElkStyleLine line;
		line.edgeIndex = l.edgeIndex;
		line.boundary = false;
		line.input = false;
		line.color = l.color;
		line.pts = l.pts;
		out.lines.append(line);
	}

	for (const OwnedSquare &c : squares)
		out.squares.append(ElkStyleSquare{c.center, c.edgeIndex, c.block});
	for (const PlacedBar &p : placedBars)
		out.bars.append(ElkStyleBar{p.block, p.input,
			QRectF(p.rect.x, p.rect.y, p.rect.w, p.rect.h)});

	// ---- 断言（绘制时数据；空 = 通过） ----
	const auto blockRects = [&]() {
		QVector<QRectF> r;
		for (const ElkStyleBlock &b : blocks)
			r.append(b.rect);
		return r;
	}();
	const auto barRects = [&]() {
		QVector<QRectF> r;
		for (const PlacedBar &p : placedBars)
			r.append(QRectF(p.rect.x, p.rect.y, p.rect.w, p.rect.h));
		return r;
	}();
	// A1 方块与块体零重叠；A2 方块中心距最近块缘 = kSqHalf。
	for (const OwnedSquare &sq : squares) {
		const QPointF &c = sq.center;
		const QRectF sr(c.x() - kSqHalf, c.y() - kSqHalf, kSqSize, kSqSize);
		for (const QRectF &br : blockRects) {
			if (rectsHit(sr, br, -0.5))
				out.violations.append(QStringLiteral("A1 方块压块体 (%1,%2)")
					.arg(c.x()).arg(c.y()));
		}
		qreal best = std::numeric_limits<qreal>::max();
		for (const QRectF &br : blockRects) {
			if (br.left() - 0.5 <= c.x() && c.x() <= br.right() + 0.5)
				best = std::min(best, std::min(std::abs(c.y() - br.top()),
					std::abs(c.y() - br.bottom())));
			if (br.top() - 0.5 <= c.y() && c.y() <= br.bottom() + 0.5)
				best = std::min(best, std::min(std::abs(c.x() - br.left()),
					std::abs(c.x() - br.right())));
		}
		if (std::abs(best - kSqHalf) > 0.6)
			out.violations.append(QStringLiteral("A2 方块中心距块缘 %1≠3").arg(best));
	}
	// A3 线端附着；A5 IO 正交；A6 同色 IO 段不重叠；A7 线不穿条/块体。
	for (const ElkStyleLine &l : out.lines) {
		for (const QPointF &end : {l.pts.first(), l.pts.last()}) {
			bool attached = false;
			for (const OwnedSquare &sq : squares) {
				if (segDist(end, sq.center) <= kSqHalf + 0.2)
					attached = true;
			}
			for (const QRectF &br : barRects) {
				if (br.adjusted(-1.2, -1.2, 1.2, 1.2).contains(end))
					attached = true;
			}
			for (const QRectF &br : blockRects) {
				if (br.adjusted(-1, -1, 1, 1).contains(end))
					attached = true;
			}
			if (!attached)
				out.violations.append(QStringLiteral("A3 线端悬空 (%1,%2)")
					.arg(end.x()).arg(end.y()));
		}
		if (l.boundary) {
			for (int i = 0; i + 1 < l.pts.size(); ++i) {
				const QPointF &a = l.pts.at(i);
				const QPointF &b = l.pts.at(i + 1);
				if (std::abs(a.x() - b.x()) > 0.01 && std::abs(a.y() - b.y()) > 0.01)
					out.violations.append(QStringLiteral("A5 IO 线非正交 边%1").arg(l.edgeIndex));
			}
		}
		for (int i = 0; i + 1 < l.pts.size(); ++i) {
			const RectR sr = segRect(l.pts.at(i), l.pts.at(i + 1));
			for (const QRectF &br : barRects) {
				const RectR shrunk{br.x() + 1.5, br.y() + 1.5,
					br.width() - 3, br.height() - 3};
				if (rectsHit(sr, shrunk, 0))
					out.violations.append(QStringLiteral("A7 线穿条 边%1").arg(l.edgeIndex));
			}
			for (const QRectF &br : blockRects) {
				const RectR shrunk{br.x() + 1, br.y() + 1,
					br.width() - 2, br.height() - 2};
				if (rectsHit(sr, shrunk, 0))
					out.violations.append(QStringLiteral("A7 线穿块体 边%1").arg(l.edgeIndex));
			}
		}
	}
	for (int i = 0; i < out.lines.size(); ++i) {
		for (int j = i + 1; j < out.lines.size(); ++j) {
			const ElkStyleLine &a = out.lines.at(i);
			const ElkStyleLine &b = out.lines.at(j);
			if (!a.boundary || !b.boundary || a.color != b.color)
				continue;
			for (int ai = 0; ai + 1 < a.pts.size(); ++ai) {
				for (int bj = 0; bj + 1 < b.pts.size(); ++bj) {
					const QPointF &a1 = a.pts.at(ai), &a2 = a.pts.at(ai + 1);
					const QPointF &b1 = b.pts.at(bj), &b2 = b.pts.at(bj + 1);
					bool touch = false;
					for (const QPointF *pa : {&a1, &a2}) {
						for (const QPointF *pb : {&b1, &b2}) {
							if (segDist(*pa, *pb) < 0.6)
								touch = true;
						}
					}
					if (touch)
						continue;
					const RectR ra = segRect(a1, a2), rb = segRect(b1, b2);
					if (rectsHit(RectR{ra.x, ra.y, ra.w, ra.h},
							RectR{rb.x, rb.y, rb.w, rb.h}, -0.2))
						out.violations.append(QStringLiteral("A6 IO 线段重叠 边%1/边%2")
							.arg(a.edgeIndex).arg(b.edgeIndex));
				}
			}
		}
	}
	for (const QRectF &br : barRects) {
		for (const QRectF &cr : blockRects) {
			if (rectsHit(br, cr, 0.5))
				out.violations.append(QStringLiteral("A8 条压块体"));
		}
		for (const OwnedSquare &sq : squares) {
			const QPointF &c = sq.center;
			if (rectsHit(br, QRectF(c.x() - kSqHalf, c.y() - kSqHalf, kSqSize, kSqSize), 0.5))
				out.violations.append(QStringLiteral("A8 条压方块"));
		}
	}
	for (int i = 0; i < barRects.size(); ++i) {
		for (int j = i + 1; j < barRects.size(); ++j) {
			if (rectsHit(barRects.at(i), barRects.at(j), 0.5))
				out.violations.append(QStringLiteral("A8 条压条"));
		}
	}

	// ---- A10 标题穿越计数（尽量级） + 外接矩形 ----
	int crossings = 0;
	QRectF bounds;
	const auto grow = [&bounds](const QRectF &r) {
		if (bounds.isNull())
			bounds = r;
		else
			bounds = bounds.united(r);
	};
	for (const OwnedSquare &sq : squares) {
		const QPointF &c = sq.center;
		const RectR sr{c.x() - kSqHalf, c.y() - kSqHalf, kSqSize, kSqSize};
		grow(QRectF(sr.x, sr.y, sr.w, sr.h));
		for (const RectR &tb : titleBands) {
			if (rectsHit(sr, tb, 0))
				++crossings;
		}
	}
	for (const QRectF &br : barRects) {
		grow(br);
		for (const RectR &tb : titleBands) {
			if (rectsHit(RectR{br.x(), br.y(), br.width(), br.height()}, tb, 0))
				++crossings;
		}
	}
	for (const ElkStyleBlock &b : blocks)
		grow(b.rect);
	for (const ElkStyleLine &l : out.lines) {
		for (int i = 0; i + 1 < l.pts.size(); ++i) {
			const RectR sr = segRect(l.pts.at(i), l.pts.at(i + 1));
			grow(QRectF(sr.x, sr.y, sr.w, sr.h));
			for (const RectR &tb : titleBands) {
				if (rectsHit(sr, tb, 0))
					++crossings;
			}
		}
	}
	out.titleCrossings = crossings;
	out.bounds = bounds;
	out.violations.append(warnings);
	return out;
}

QColor moduleLineColorAt(int index)
{
	if (index < 0)
		index = 0;
	return kPalette[index % 9];
}

} // namespace svedit::diagram
