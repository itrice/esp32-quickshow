"""生成 4 张适合 7.5" 800x480 黑白电子墨水屏的 Todo 看板测试图。

设计原则（避免 Floyd-Steinberg 抖动产生麻点）：
  - 纯 1-bit（黑 #000 / 白 #fff），无灰度、无渐变、无阴影
  - 标题与正文用大字号，线条 >= 2px，留白充足
  - 生成到 web/images/，可直接被 mini web site 缩放/二值化后在 ESP32 显示

依赖：Pillow（pip install pillow），字体使用 Windows 自带微软雅黑。
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
OUT = Path(__file__).resolve().parents[1] / "web" / "images"
OUT.mkdir(parents=True, exist_ok=True)

FONT_DIR = Path("C:/Windows/Fonts")
FONT_BOLD = FONT_DIR / "msyhbd.ttc"
FONT_REG = FONT_DIR / "msyh.ttc"


def font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    path = FONT_BOLD if bold else FONT_REG
    if path.exists():
        return ImageFont.truetype(str(path), size)
    return ImageFont.load_default()


def new_page() -> tuple[Image.Image, ImageDraw.ImageDraw]:
    img = Image.new("1", (W, H), 255)
    return img, ImageDraw.Draw(img)


def header(draw: ImageDraw.ImageDraw, title: str, right: str) -> None:
    draw.rectangle((0, 0, W, 84), fill=0)
    draw.text((28, 18), title, font=font(40, True), fill=255)
    bbox = draw.textbbox((0, 0), right, font=font(22))
    draw.text((W - 28 - (bbox[2] - bbox[0]), 32), right, font=font(22), fill=255)
    draw.rectangle((0, 84, W, 90), fill=0)


def footer(draw: ImageDraw.ImageDraw, text: str = "QuickShow  /  7.5\" ePaper 800x480") -> None:
    draw.rectangle((28, H - 44, W - 28, H - 42), fill=0)
    draw.text((28, H - 36), text, font=font(16), fill=0)


def checkbox(draw: ImageDraw.ImageDraw, x: int, y: int, size: int = 28,
             done: bool = False, width: int = 3) -> None:
    draw.rectangle((x, y, x + size, y + size), outline=0, width=width)
    if done:
        draw.rectangle((x + 6, y + 6, x + size - 6, y + size - 6), fill=0)


def task_line(draw: ImageDraw.ImageDraw, x: int, y: int, text: str,
              done: bool = False, size: int = 25) -> None:
    checkbox(draw, x, y + 2, done=done)
    tx = x + 44
    f = font(size)
    draw.text((tx, y), text, font=f, fill=0)
    if done:
        bbox = draw.textbbox((tx, y), text, font=f)
        mid = y + (bbox[3] - bbox[1]) // 2 + 8
        draw.line((tx - 2, mid, bbox[2] + 4, mid), fill=0, width=3)


def save(img: Image.Image, name: str) -> None:
    path = OUT / name
    img.save(path, format="PNG", optimize=True)
    print(f"generated {name}  ({path.stat().st_size} bytes)")


# ---------------------------------------------------------------- 1. 今日待办
def make_today() -> None:
    img, d = new_page()
    header(d, "今日待办", "12/31  THU")
    items = [
        ("确认墨水屏显示与按键正常", True),
        ("上传本周产品看板图片", False),
        ("回复客户邮件与报价单", False),
        ("整理项目验收文档", False),
        ("20:00 团队周会同步进度", False),
    ]
    for i, (text, done) in enumerate(items):
        y = 118 + i * 62
        task_line(d, 36, y, text, done)
        d.line((36, y + 52, W - 36, y + 52), fill=0, width=1)
    footer(d, "1 / 5 已完成   ·   按 KEY1 / KEY2 翻页")
    save(img, "01_todo_today.png")


# ---------------------------------------------------------------- 2. 三栏看板
def make_kanban() -> None:
    img, d = new_page()
    header(d, "项目看板", "KANBAN")
    cols = [
        ("待办", ["设计新首页", "补充单元测试", "整理发布说明"]),
        ("进行中", ["固件联调", "图片压缩优化", "配网体验打磨"]),
        ("已完成", ["扫码配网", "上传 / 删除", "UC8179 全刷"]),
    ]
    gap, margin = 18, 24
    cw = (W - 2 * margin - 2 * gap) // 3
    top, bottom = 108, H - 56
    for ci, (title, cards) in enumerate(cols):
        x = margin + ci * (cw + gap)
        d.rectangle((x, top, x + cw, bottom), outline=0, width=3)
        d.rectangle((x, top, x + cw, top + 42), fill=0)
        d.text((x + 14, top + 8), title, font=font(24, True), fill=255)
        cy = top + 56
        for text in cards:
            d.rectangle((x + 10, cy, x + cw - 10, cy + 78), outline=0, width=2)
            d.rectangle((x + 10, cy, x + 16, cy + 78), fill=0)  # 左侧状态条
            d.text((x + 26, cy + 24), text, font=font(20, True), fill=0)
            cy += 90
    footer(d, "每栏 3 项   ·   TODO / DOING / DONE")
    save(img, "02_todo_kanban.png")


# ---------------------------------------------------------------- 3. 本周计划
def make_weekly() -> None:
    img, d = new_page()
    header(d, "本周计划", "12/28 - 01/03")
    days = [
        ("周一", "需求评审与任务拆分", True),
        ("周二", "后端图片接口开发", True),
        ("周三", "ESP32 驱动与显示调试", True),
        ("周四", "上传 / 删除管理页上线", False),
        ("周五", "整机联调与稳定性测试", False),
        ("周六", "整理文档与交付清单", False),
        ("周日", "休息 / 下周规划", False),
    ]
    for i, (day, text, done) in enumerate(days):
        y = 104 + i * 48
        d.text((32, y + 4), day, font=font(23, True), fill=0)
        d.line((112, y + 2, 112, y + 42), fill=0, width=2)
        task_line(d, 132, y + 2, text, done, size=22)
        d.line((32, y + 46, W - 32, y + 46), fill=0, width=1)
    footer(d, "3 / 7 已完成")
    save(img, "03_todo_weekly.png")


# ---------------------------------------------------------------- 4. 巡检清单
def make_checklist() -> None:
    img, d = new_page()
    header(d, "设备巡检清单", "CHECKLIST")
    groups = [
        ("硬件", ["电源与接线牢固", "屏幕供电 3.3V 正常", "Key1 / Key2 回弹正常"]),
        ("网络", ["2.4GHz Wi-Fi 信号稳定", "API 服务局域网可达", "设备 IP 未冲突"]),
        ("显示", ["图片顺序与看板一致", "黑白极性正确不反色", "全刷约 5 秒无残影"]),
    ]
    y = 102
    for title, items in groups:
        d.rectangle((30, y, 126, y + 26), fill=0)
        d.text((42, y + 3), title, font=font(17, True), fill=255)
        y += 30
        for text in items:
            checkbox(d, 48, y + 1, size=20, done=False, width=2)
            d.text((80, y), text, font=font(18), fill=0)
            y += 25
        y += 5
    footer(d, "巡检完成请在对应项打勾")
    save(img, "04_todo_checklist.png")


if __name__ == "__main__":
    make_today()
    make_kanban()
    make_weekly()
    make_checklist()
    print("done. 刷新管理页或上传这些图片即可在墨水屏查看。")
