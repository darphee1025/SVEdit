"""Regenerate the bundled Latin-only fallback from LXGW WenKai Mono (SIL OFL 1.1)."""
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont

fonts = Path(__file__).resolve().parents[1] / "resources" / "fonts"
font = TTFont(fonts / "LXGWWenKaiMono-Medium.ttf", recalcTimestamp=False)
options = subset.Options()
options.name_IDs = ["*"]  # Keep the original copyright and license records.
options.recalc_timestamp = False
subsetter = subset.Subsetter(options)
subsetter.populate(unicodes=range(0x0250))
subsetter.subset(font)

names = font["name"]
for index, value in {
    1: "SVEdit Latin Mono", 2: "Regular", 3: "SVEditLatinMono-Regular",
    4: "SVEdit Latin Mono", 6: "SVEditLatinMono-Regular",
    16: "SVEdit Latin Mono", 17: "Regular",
}.items():
    names.removeNames(nameID=index)
    names.setName(value, index, 3, 1, 0x409)
font["OS/2"].recalcCodePageRanges(font)
font.save(fonts / "SVEditLatinMono-Regular.ttf")
