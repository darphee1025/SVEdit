"""拼音词库筛选规则（构建期与本地用户词库导入共用）。

目标：保留常用词与 EDA/电子/半导体/软件/芯片/视频编解码领域词；
删除人名、地名、体育、美容、生物/医学等明显无关领域。

规则顺序：
  1. 显式领域词表（tools/domain_terms.tsv）优先保留；
  2. 体育/美容/生物关键词直接排除；
  3. 地名（明显后缀、主要地名、jieba ns）、人名（jieba nr + 常见姓氏）、
     机构/其他专名（nt/nz，低频）排除；
  4. 强技术关键词保留；
  5. 其余常用词/有词频词/短尾词保留。

这是启发式规则，不追求 100% 词义分类；构建脚本会输出排除统计与样例。
"""
from __future__ import annotations

import os
import unicodedata
from dataclasses import dataclass, field
from typing import Iterable


def _path(name: str) -> str:
    return os.path.join(os.path.dirname(os.path.abspath(__file__)), name)


def has_invalid_unicode(word: str) -> bool:
    """拒绝私有区与未赋码字符；它们无法稳定显示，也不应进入随包词库。"""
    return any(unicodedata.category(ch) in {"Co", "Cn"} for ch in word)


def load_domain_terms(path: str | None = None) -> dict[str, tuple[str, int]]:
    """返回 词 -> (拼音, 权重)。"""
    result: dict[str, tuple[str, int]] = {}
    with open(path or _path("domain_terms.tsv"), encoding="utf-8") as handle:
        for line in handle:
            line = line.rstrip("\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 3:
                continue
            word, pinyin, weight = parts[0].strip(), parts[1].strip(), parts[2].strip()
            try:
                value = int(weight)
            except ValueError:
                value = 10000
            if word and pinyin and not has_invalid_unicode(word):
                result[word] = (pinyin, value)
    return result


SPORTS = frozenset("""
足球 篮球 排球 网球 羽毛球 乒乓球 棒球 高尔夫 球队 球员 联赛 赛事 冠军 亚军
教练 运动员 运动 奥运 世界杯 体育 健身 瑜伽 滑雪 游泳 跑步 马拉松 体操 击剑
拳击 赛车 球场 体育馆 球迷 主教练 前锋 后卫 中场 进球 射门 比分 赛季 锦标赛
全运会 亚运会 奥运会 足球场 篮球场 排球场 网球场 高尔夫球 乒乓球拍
""".split())

BEAUTY = frozenset("""
美容 化妆 护肤 口红 粉底 面膜 香水 美甲 发型 减肥 整形 美发 洗发 沐浴 乳液
面霜 眼影 睫毛 美妆 彩妆 护肤霜 洗面奶 祛痘 美白 瘦身 纹身 化妆品 护肤品
美容院 理发店 美甲店 化妆师 美容师 烫发 染发 护发 眼霜 精华液 防晒霜
""".split())

BIOLOGY = frozenset("""
细胞 基因 蛋白 生物 物种 植物 动物 医学 疾病 药物 细菌 病毒 免疫 遗传 生态
生理 解剖 临床 诊断 治疗 医院 医生 患者 症状 感染 疫苗 抗生素 神经元 染色体
微生物 生物学 基因组 蛋白质 临床试验 病理 解剖学 药理学 草药 中药 西药 手术
护理 病房 门诊 急诊 体检 保健 养身 养生
""".split())

# 技术领域关键词：用于保留“常用词”之外的技术词。放在体育/地名/人名之后匹配，
# 因此“运动员”不会被“运动”相关词误保留；显式领域词表优先于所有排除规则。
DOMAIN_KEYWORDS = frozenset("""
芯片 集成电路 半导体 晶圆 光刻 刻蚀 封装 流片 制程 工艺节点 晶体管 场效应
二极管 三极管 电阻 电容 电感 电路 模拟 数字 混合信号 射频 天线 传感器
放大器 滤波器 振荡器 锁相环 转换器 模数 数模 电源 功耗 低功耗 时钟 复位
寄存器 触发器 锁存器 状态机 流水线 数据通路 总线 协议 接口 存储器 缓存
内存 控制器 处理器 微处理器 单片机 片上系统 门阵列 可编程 网表 标准单元
宏单元 知识产权核 综合 时序 布局 布线 验证 仿真 断言 覆盖率 波形 仿真器
逻辑分析仪 示波器 测试平台 测试用例 回归测试 形式验证 等价性检查 功耗分析
信号完整性 电源完整性 版图 设计规则 寄生参数 硬件描述语言 原型验证 嵌入式
中断 定时器 串行 异步 以太网 局域网 串行器 解串器 数据率 时钟树 跨时钟域
同步器 亚稳态 扫描链 内建自测试 边界扫描 可测试性 电迁移 闩锁 静电放电
电磁兼容 焊盘 凸点 硅通孔 芯粒 三维封装 软件 程序 代码 编译器 解释器 汇编
链接器 调试器 开发环境 版本控制 仓库 分支 合并 提交 代码审查 单元测试
集成测试 系统测试 自动化测试 持续集成 持续交付 构建系统 依赖管理 操作系统
内核 驱动 文件系统 进程 线程 协程 并发 并行 同步 互斥锁 信号量 内存管理
虚拟内存 垃圾回收 数据结构 算法 排序 查找 哈希表 二叉树 图算法 动态规划
设计模式 面向对象 函数式 泛型 模板 回调 事件循环 消息队列 微服务 分布式
数据库 索引 事务 查询优化 缓存策略 网络协议 套接字 服务器 客户端 负载均衡
容器 虚拟机 云计算 固件 裸机 实时操作系统 启动加载 设备树 交叉编译 工具链
命令行 脚本 日志 异常处理 内存泄漏 竞态条件 死锁 重构 性能优化 视频 图像
编码 解码 压缩 解压 码流 码率 帧率 分辨率 像素 色度 亮度 色彩 色域 采样
量化 变换 熵 预测 运动估计 运动补偿 运动矢量 参考帧 关键帧 帧内 帧间 环路
去块 滤波 交错 逐行 流媒体 直播 点播 摄像头 渲染 显示 高清 超高清 色域
信噪比 结构相似性 计算机视觉 图形 图像处理 编码器 解码器 编解码
""".split())

ORG_SUFFIXES = (
    "公司", "集团", "科技", "有限", "股份", "银行", "医院", "大学", "学院",
    "研究院", "研究所", "协会", "联盟", "委员会", "办事处", "管理局", "电视台",
    "出版社", "报社", "酒店", "餐厅", "工厂", "实业", "投资", "控股", "咨询",
    "传媒", "学校", "培训", "政府", "法院", "检察院", "公安", "部队", "军区",
    "药房", "门诊", "诊所",
)

PLACE_SUFFIXES = (
    "省", "市", "县", "区", "镇", "乡", "村", "路", "街", "道", "巷", "州",
    "国", "岛", "山", "河", "湖", "海", "江", "港", "机场", "车站", "大学",
    "学院", "公司", "集团", "银行", "医院", "政府", "委员会", "协会", "联盟",
    "组织", "机构", "研究所", "研究院", "出版社", "书店", "电视台", "报社",
    "公园", "广场", "酒店", "体育馆", "球场",
)

MAJOR_PLACES = frozenset("""
北京 上海 天津 重庆 河北 山西 辽宁 吉林 黑龙江 江苏 浙江 安徽 福建 江西 山东
河南 湖北 湖南 广东 海南 四川 贵州 云南 陕西 甘肃 青海 台湾 内蒙古 广西 西藏
宁夏 新疆 香港 澳门 中国 美国 日本 韩国 英国 法国 德国 俄罗斯 印度 加拿大
澳大利亚 意大利 西班牙 巴西 广州 深圳 杭州 南京 武汉 成都 西安 苏州 郑州
长沙 青岛 沈阳 大连 厦门 福州 济南 合肥 昆明 哈尔滨 长春 石家庄 太原 南昌
贵阳 南宁 兰州 西宁 银川 乌鲁木齐 呼和浩特 拉萨 海口 三亚 无锡 宁波 佛山
东莞 珠海 中山 惠州 温州 常州 徐州 烟台 洛阳 唐山 保定 廊坊 秦皇岛 邯郸
包头 鄂尔多斯 大庆 齐齐哈尔 鞍山 抚顺 本溪 丹东 锦州 营口 阜新 辽阳 盘锦
铁岭 朝阳 葫芦岛 北京市 上海市 天津市 重庆市 香港特别行政区 澳门特别行政区
""".split())

# 地名后缀的通用名词：不是一个具体地名，不能因为后缀被删。
COMMON_EXCEPTIONS = frozenset("""
城市 国家 地区 市场 社区 小区 市区 郊区 山区 河流 海洋 港口 道路 街道 大学
学院 公司 集团 银行 医院 政府 机构 组织 协会 联盟 公园 广场 酒店 机场 车站
书店 报社 电视台 出版社 研究所 研究院 上市公司 中文 语言 文字 名字 姓名
中国话 中国人 中国历史 中国文化 中国经济 中国社会 中国文学 中国语言 中国音乐
中国电影 中国艺术 中国教育 中国科技 中国工业 中国农业 中国军事 中国政治 中国法律
中国哲学 中国思想 中国传统 中国生活 中国人民 中国菜 中国功夫 中国制造 中国市场
""".split())

SURNAMES = frozenset("""
赵钱孙李周吴郑王冯陈褚卫蒋沈韩杨朱秦尤许何吕施张孔曹严华金魏陶姜戚谢邹喻柏
水窦章云苏潘葛奚范彭郎鲁韦昌马苗凤花方俞任袁柳鲍史唐费廉岑薛雷贺倪汤滕殷罗
毕郝邬安常乐于时傅皮卞齐康伍余元卜顾孟平黄和穆萧尹姚邵湛汪祁毛禹狄米贝明臧
计伏成戴谈宋茅庞熊纪舒屈项祝董梁杜阮蓝闵席季麻强贾路娄危江童颜郭梅盛林刁钟
徐邱骆高夏蔡田樊胡凌霍虞万支柯昝管卢莫经房裘缪干解应宗丁宣邓郁单杭洪包诸左
石崔吉钮龚程嵇邢滑裴陆荣翁荀羊於惠甄曲家封芮羿储靳汲邴糜松井段富巫乌焦巴弓
牧隗山谷车侯宓蓬全郗班仰秋仲伊宫宁仇栾暴甘钭厉戎祖武符刘景詹束龙叶幸司韶郜
黎蓟薄印宿白怀蒲邰从鄂索咸籍赖卓蔺屠蒙池乔阴胥能苍双闻莘党翟谭贡劳逄姬申扶
堵冉宰郦雍郤璩桑桂濮牛寿通边扈燕冀郏浦尚农温别庄晏柴瞿阎充慕连茹习宦艾鱼容
向古易慎戈廖庾终暨居衡步都耿满弘匡国文寇广禄阙东欧殳沃利蔚越夔隆师巩厍聂晁
勾敖融冷訾辛阚那简饶空曾毋沙乜养鞠须丰巢关蒯相查后荆红游竺权逯盖益桓公
""".replace("\n", "").replace(" ", ""))


def has_place_suffix(word: str) -> bool:
    for suffix in PLACE_SUFFIXES:
        if word.endswith(suffix) and len(word) > len(suffix) + 1:
            return True
    return False


def is_domain_word(word: str, domain_terms: dict[str, tuple[str, int]]) -> bool:
    if word in domain_terms:
        return True
    return any(keyword in word for keyword in DOMAIN_KEYWORDS)


@dataclass
class FilterDecision:
    keep: bool
    reason: str


def decide(word: str, pos: str, freq: int, common: bool,
           domain_terms: dict[str, tuple[str, int]]) -> FilterDecision:
    """对一条词条做筛选；pos 为空表示无 jieba 词性。"""
    if has_invalid_unicode(word):
        return FilterDecision(False, "invalid_unicode")
    if word in domain_terms:
        return FilterDecision(True, "domain_explicit")
    if any(keyword in word for keyword in SPORTS):
        return FilterDecision(False, "sports")
    if any(keyword in word for keyword in BEAUTY):
        return FilterDecision(False, "beauty")
    if any(keyword in word for keyword in BIOLOGY):
        return FilterDecision(False, "biology")

    if word in MAJOR_PLACES:
        return FilterDecision(False, "place")
    if word in COMMON_EXCEPTIONS:
        return FilterDecision(True, "common_generic")
    # 长地名/机构名常见“北京某某科技”“上海某某大学”这类前缀结构。
    for place in MAJOR_PLACES:
        # 只把明显更长的“地名前缀 + 机构/地点”判为地名；“中国话/中国历史/北京时间”
        # 这类常用词不因国家/城市前缀被误删。
        if len(place) >= 2 and word.startswith(place) and len(word) > len(place) + 2:
            return FilterDecision(False, "place_prefix")
    for suffix in ORG_SUFFIXES:
        if word.endswith(suffix) and len(word) > len(suffix) + 1 \
                and pos not in {"i", "l", "v", "a", "vn", "z", "d", "t"}:
            return FilterDecision(False, "organization_suffix")
    if has_place_suffix(word) and pos not in {"i", "l", "v", "a", "vn", "z", "d", "t"}:
        return FilterDecision(False, "place_suffix")
    if pos.startswith("ns") and len(word) >= 2:
        return FilterDecision(False, "place_ns")

    if len(word) in (2, 3) and word[0] in SURNAMES \
            and (pos.startswith("nr") or (not pos and not common)):
        return FilterDecision(False, "person")
    if pos == "nt":
        return FilterDecision(False, "organization")
    if pos == "nz" and not common and freq < 1000:
        return FilterDecision(False, "proper_noun")

    if any(keyword in word for keyword in DOMAIN_KEYWORDS):
        return FilterDecision(True, "domain_keyword")
    if common:
        return FilterDecision(True, "common")
    if freq > 0:
        return FilterDecision(True, "frequency")
    return FilterDecision(True, "long_tail")


def filter_stats(decisions: Iterable[FilterDecision]) -> dict[str, int]:
    stats: dict[str, int] = {}
    for decision in decisions:
        if not decision.keep:
            stats[decision.reason] = stats.get(decision.reason, 0) + 1
    return stats
