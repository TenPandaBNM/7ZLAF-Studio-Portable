"""Shared scenegraph data model for the 7ZLAF Studio Adobe XD & SVG exporter."""

from __future__ import annotations

from dataclasses import dataclass, field
import uuid

XD_NAMESPACE = uuid.UUID("721af000-721a-4721-a721-721af570d100")
PREVIOUS_ARTBOARD = "@previous"
DEMO_COVER_ART_PATH = "exports/adobe-xd/assets/demo-cover-art.png"
APP_LOGO_PATH = "assets/7zlaf-studio-icon-512.png"
DEFAULT_ALBUM_ART_PATH = "assets/default-album-art.png"
ANDROID_LOGO_PATH = "android/app/src/main/res/drawable-nodpi/player_logo.png"
ANDROID_M3_LOGO_PATH = "exports/adobe-xd/assets/android-player-logo-m3.png"
TENPANDABNM_LOGO_PATH = "exports/adobe-xd/assets/tenpandabnm-logo.png"
ACEHERCULES_LOGO_PATH = "exports/adobe-xd/assets/acehercules-logo.png"
SLINT_BADGE_PATH = "exports/adobe-xd/assets/made-with-slint-badge.png"


def slug_to_uid(slug: str) -> str:
    return str(uuid.uuid5(XD_NAMESPACE, slug))


@dataclass
class ColorSwatch:
    name: str
    hex_color: str
    alpha: float = 1.0


@dataclass
class GradientStop:
    offset: float          # 0.0 .. 1.0
    hex_color: str
    alpha: float = 1.0


@dataclass
class LinearGradient:
    angle_deg: float       # CSS-style degrees (180 = top-to-bottom, 90 = left-to-right)
    stops: list[GradientStop]


@dataclass
class RadialGradient:
    stops: list[GradientStop]
    cx: float = 0.5
    cy: float = 0.5
    r: float = 0.5


@dataclass
class DropShadow:
    dx: float = 0.0
    dy: float = 4.0
    blur: float = 12.0
    hex_color: str = "#000000"
    alpha: float = 0.35


@dataclass
class Blur:
    amount: float = 16.0          # 0..50 px blur radius
    brightness: float = 0.0       # -50..50 (background blur brightness shift)
    fill_opacity: float = 0.75    # 0.0..1.0 (shape fill tint multiplier over blurred backdrop)
    background: bool = False      # True = Background Blur (frosted glass), False = Object Blur


FillType = str | LinearGradient | RadialGradient | None


@dataclass
class Rect:
    name: str
    x: float
    y: float
    width: float
    height: float
    fill: FillType = None
    fill_alpha: float = 1.0
    stroke: str | None = None
    stroke_width: float = 1.0
    stroke_alpha: float = 1.0
    radius: float | tuple[float, float, float, float] = 0.0
    opacity: float = 1.0
    shadow: DropShadow | None = None
    dash: list[float] | None = None
    link_to: str | None = None   # target Artboard.slug for XD prototype interaction
    blur: Blur | None = None


@dataclass
class ImageRect:
    name: str
    x: float
    y: float
    width: float
    height: float
    image_path: str
    scale_behavior: str = "cover"
    radius: float | tuple[float, float, float, float] = 0.0
    opacity: float = 1.0
    blur: Blur | None = None
    shadow: DropShadow | None = None
    stroke: str | None = None
    stroke_width: float = 0.0
    link_to: str | None = None


@dataclass
class Circle:
    name: str
    cx: float
    cy: float
    r: float
    fill: FillType = None
    fill_alpha: float = 1.0
    stroke: str | None = None
    stroke_width: float = 1.0
    opacity: float = 1.0
    shadow: DropShadow | None = None
    link_to: str | None = None
    blur: Blur | None = None


@dataclass
class Line:
    name: str
    x1: float
    y1: float
    x2: float
    y2: float
    stroke: str = "#668b9e"
    stroke_width: float = 1.0
    opacity: float = 1.0
    dash: list[float] | None = None


@dataclass
class Path:
    name: str
    x: float
    y: float
    d: str
    width: float = 24.0
    height: float = 24.0
    viewbox_w: float = 24.0
    viewbox_h: float = 24.0
    fill: str | None = None
    stroke: str | None = None
    stroke_width: float = 1.5
    opacity: float = 1.0
    link_to: str | None = None
    blur: Blur | None = None


@dataclass
class Text:
    name: str
    x: float
    y: float                     # Top of text bounding box (compilers convert to baseline)
    text: str
    font_size: float = 13.0
    color: str = "#e4f0f7"
    font_family: str = "Segoe UI"
    font_weight: str = "Regular" # "Regular", "Semibold", "Bold", "Consolas"
    align: str = "left"          # "left", "center", "right"
    width: float | None = None
    height: float | None = None
    line_height: float | None = None
    opacity: float = 1.0
    link_to: str | None = None


@dataclass
class Group:
    name: str
    x: float = 0.0
    y: float = 0.0
    children: list = field(default_factory=list) # Coordinates relative to (x, y)
    opacity: float = 1.0
    shadow: DropShadow | None = None
    link_to: str | None = None
    blur: Blur | None = None


@dataclass
class Artboard:
    slug: str
    name: str
    width: float
    height: float
    fill: FillType = "#203847"
    children: list = field(default_factory=list)
    category: str = "Desktop"
    x: float = 0.0
    y: float = 0.0
    viewport_height: float | None = None
    escape_to: str | None = None

    @property
    def uid(self) -> str:
        return slug_to_uid(self.slug)


@dataclass
class CharacterStyle:
    name: str
    font_family: str = "Segoe UI"
    font_weight: str = "Regular"
    font_size: float = 13.0
    color: str = "#e4f0f7"
    char_spacing: float = 0.0
    line_spacing: float = 0.0
    underline: bool = False
    strikethrough: bool = False
    text_transform: str = "none"


@dataclass
class GradientAsset:
    name: str
    gradient: LinearGradient | RadialGradient


@dataclass
class ComponentStateDef:
    slug: str
    name: str
    children: list = field(default_factory=list)
    trigger: str = "hover"
    return_trigger: str | None = None
    transition: str = "auto-animate"
    duration: float = 0.2
    easing: str = "ease-out"
    width: float | None = None
    height: float | None = None


@dataclass
class ComponentDef:
    slug: str
    name: str
    width: float
    height: float
    children: list = field(default_factory=list)
    category: str = "UI Kit"
    states: list[ComponentStateDef] = field(default_factory=list)


@dataclass
class Document:
    title: str
    version: str
    swatches: list[ColorSwatch]
    artboards: list[Artboard]
    character_styles: list[CharacterStyle] = field(default_factory=list)
    gradients: list[GradientAsset] = field(default_factory=list)
    components: list[ComponentDef] = field(default_factory=list)
    is_sticker_sheet: bool = True
