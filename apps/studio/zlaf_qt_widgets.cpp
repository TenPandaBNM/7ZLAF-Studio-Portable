#include "zlaf_qt_widgets.hpp"

#include <QApplication>
#include <QGraphicsBlurEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QHeaderView>
#include <QKeySequence>
#include <QLinearGradient>
#include <QOperatingSystemVersion>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QScreen>
#include <QShortcut>
#include <QSizePolicy>

#include <algorithm>
#include <cmath>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <dwmapi.h>
#endif

namespace zlaf::qt {

bool windows_backdrop_supported() {
#ifdef _WIN32
    if (QApplication::platformName().compare(QStringLiteral("windows"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const auto ver = QOperatingSystemVersion::current();
    return ver.majorVersion() > 10 || (ver.majorVersion() == 10 && ver.microVersion() >= 22621);
#else
    return false;
#endif
}

QString apply_native_window_style(QWidget *widget, bool dark, std::optional<bool> mica) {
#ifdef _WIN32
    if (!widget || QApplication::platformName().compare(QStringLiteral("windows"), Qt::CaseInsensitive) != 0) {
        return {};
    }
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (!hwnd) return {};
    BOOL dark_val = dark ? TRUE : FALSE;
    HRESULT hr = DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark_val, sizeof(dark_val));
    if (FAILED(hr)) {
        return QStringLiteral("Windows title-bar theme failed (0x%1).")
            .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
    }
    if (mica.has_value()) {
        int backdrop = *mica ? 2 /* DWMSBT_MAINWINDOW */ : 1 /* DWMSBT_NONE */;
        hr = DwmSetWindowAttribute(hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop));
        if (FAILED(hr)) {
            return QStringLiteral("Windows Mica request failed (0x%1).")
                .arg(static_cast<uint32_t>(hr), 8, 16, QLatin1Char('0'));
        }
    }
    return {};
#else
    (void)widget;
    (void)dark;
    (void)mica;
    return {};
#endif
}

std::pair<QFrame *, QVBoxLayout *> make_panel() {
    auto *frame = new QFrame();
    frame->setObjectName(QStringLiteral("panel"));
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);
    return {frame, layout};
}

QWidget *make_heading(const QString &text, const QString &subtitle) {
    auto *box = new QWidget();
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *title = new QLabel(text);
    title->setObjectName(QStringLiteral("title"));
    auto *note = new QLabel(subtitle);
    note->setObjectName(QStringLiteral("subtitle"));
    note->setWordWrap(true);
    layout->addWidget(title);
    layout->addWidget(note);
    return box;
}

QTableWidget *make_table(const QStringList &headers) {
    auto *widget = new QTableWidget(0, headers.size());
    widget->setHorizontalHeaderLabels(headers);
    widget->setAlternatingRowColors(true);
    widget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    widget->verticalHeader()->setVisible(false);
    widget->horizontalHeader()->setStretchLastSection(true);
    return widget;
}

GlassBackground::GlassBackground(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("glassBackground"));
}

void GlassBackground::set_artwork_enabled(bool enabled) {
    if (artwork_enabled_ != enabled) {
        artwork_enabled_ = enabled;
        update();
    }
}

void GlassBackground::set_artwork(const QPixmap &artwork) {
    if (artwork_.cacheKey() != artwork.cacheKey()) {
        artwork_ = artwork;
        update();
    }
}

void GlassBackground::set_dark(bool dark) {
    if (dark_ != dark) {
        dark_ = dark;
        update();
    }
}

void GlassBackground::set_shaft_strength(int strength) {
    if (shaft_strength_ != strength) {
        shaft_strength_ = strength;
        update();
    }
}

void GlassBackground::set_glass_effects(int blur_radius, int edge_strength) {
    if (blur_radius_ != blur_radius || edge_strength_ != edge_strength) {
        blur_radius_ = blur_radius;
        edge_strength_ = edge_strength;
        update();
    }
}

void GlassBackground::paintEvent(QPaintEvent * /*event*/) {
    const int w = width();
    const int h = height();
    if (w <= 0 || h <= 0) return;
    const qreal ratio = devicePixelRatioF();
    const CacheKey key{
        w, h, static_cast<int>(std::lround(ratio * 1000.0)),
        dark_, blur_radius_,
        artwork_enabled_ ? artwork_.cacheKey() : 0
    };
    if (!(key == bg_key_)) {
        bg_image_ = render_background(w, h, ratio);
        bg_key_ = key;
    }
    QPainter painter(this);
    painter.drawImage(QRectF(0, 0, w, h), bg_image_);
    if (shaft_strength_ > 0) {
        paint_light_shafts(painter, w, h);
    }
    if (edge_strength_ > 0) {
        paint_glass_edges(painter, w, h);
    }
}

QImage GlassBackground::render_background(int w, int h, qreal ratio) const {
    QImage image(
        std::max(1, static_cast<int>(std::lround(w * ratio))),
        std::max(1, static_cast<int>(std::lround(h * ratio))),
        QImage::Format_ARGB32_Premultiplied
    );
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);

    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        QLinearGradient base(0, 0, w, h);
        base.setColorAt(0.0, QColor(dark_ ? "#2b495a" : "#f5fbff"));
        base.setColorAt(0.45, QColor(dark_ ? "#1b3546" : "#d1eaf7"));
        base.setColorAt(1.0, QColor(dark_ ? "#294555" : "#e8f5fc"));
        painter.fillRect(QRectF(0, 0, w, h), base);

        if (artwork_enabled_ && !artwork_.isNull() && artwork_.width() > 0 && artwork_.height() > 0) {
            const qreal aw = artwork_.width();
            const qreal ah = artwork_.height();
            const qreal scale = std::max(static_cast<qreal>(w) / aw, static_cast<qreal>(h) / ah);
            const qreal cw = w / scale;
            const qreal ch = h / scale;
            const QRectF src((aw - cw) / 2.0, (ah - ch) / 2.0, cw, ch);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawPixmap(QRectF(0, 0, w, h), artwork_, src);
            painter.fillRect(QRectF(0, 0, w, h), dark_ ? QColor(24, 47, 61, 190) : QColor(216, 238, 249, 195));
        }

        QRadialGradient glow(w * 0.62, h * 0.23, std::max(w, h) * 0.7);
        glow.setColorAt(0.0, QColor(255, 255, 255, dark_ ? 25 : 185));
        glow.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.fillRect(QRectF(0, 0, w, h), glow);

        QPainterPath ribbon;
        ribbon.moveTo(-w * 0.1, h * 0.66);
        ribbon.cubicTo(w * 0.23, h * 0.34, w * 0.52, h * 0.78, w * 1.1, h * 0.36);
        ribbon.lineTo(w * 1.1, h * 0.58);
        ribbon.cubicTo(w * 0.55, h * 0.91, w * 0.22, h * 0.49, -w * 0.1, h * 0.83);
        ribbon.closeSubpath();

        QLinearGradient shine(0, h * 0.35, 0, h * 0.9);
        shine.setColorAt(0.0, QColor(255, 255, 255, dark_ ? 22 : 105));
        shine.setColorAt(0.5, QColor(119, 191, 224, dark_ ? 25 : 52));
        shine.setColorAt(1.0, QColor(255, 255, 255, dark_ ? 12 : 55));
        painter.fillPath(ribbon, shine);
    }

    if (blur_radius_ <= 0) {
        return image;
    }

    QGraphicsScene scene;
    scene.setSceneRect(0, 0, w, h);
    QGraphicsPixmapItem *item = scene.addPixmap(QPixmap::fromImage(image));
    auto *effect = new QGraphicsBlurEffect();
    effect->setBlurRadius(blur_radius_);
    item->setGraphicsEffect(effect);

    QImage blurred(image.size(), QImage::Format_ARGB32_Premultiplied);
    blurred.setDevicePixelRatio(ratio);
    blurred.fill(QColor(dark_ ? "#203847" : "#e8f5fc"));
    {
        QPainter output(&blurred);
        scene.render(&output, QRectF(0, 0, w, h), QRectF(0, 0, w, h));
    }
    return blurred;
}

void GlassBackground::paint_light_shafts(QPainter &painter, int w, int h) const {
    painter.setRenderHint(QPainter::Antialiasing);
    static constexpr std::array<std::pair<qreal, qreal>, 3> kBeams = {{
        {0.15, 0.39}, {0.36, 0.68}, {0.68, 0.94}
    }};
    const int alpha = std::clamp(static_cast<int>(std::lround(shaft_strength_ * 0.7)), 0, 255);
    for (const auto &[start, end] : kBeams) {
        QPainterPath shaft;
        shaft.moveTo(w * start, 0);
        shaft.lineTo(w * (start + 0.065), 0);
        shaft.lineTo(w * end, h);
        shaft.lineTo(w * (end - 0.12), h);
        shaft.closeSubpath();
        QLinearGradient light(0, 0, w * 0.5, h);
        light.setColorAt(0.0, QColor(255, 255, 255, alpha));
        light.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.fillPath(shaft, light);
    }
}

void GlassBackground::paint_glass_edges(QPainter &painter, int w, int h) const {
    const qreal edge = std::min({12.0, w / 4.0, h / 4.0});
    if (edge <= 0.0) return;
    const qreal strength = edge_strength_ / 100.0;
    painter.setOpacity(strength * 0.6);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal ratio = bg_image_.devicePixelRatio();
    painter.drawImage(QRectF(0, 0, edge, h), bg_image_, QRectF(edge * ratio, 0, edge * 2.0 * ratio, h * ratio));
    painter.drawImage(QRectF(w - edge, 0, edge, h), bg_image_, QRectF((w - edge * 3.0) * ratio, 0, edge * 2.0 * ratio, h * ratio));
    painter.setOpacity(1.0);

    QLinearGradient rim_l(0, 0, edge, 0);
    rim_l.setColorAt(0.0, QColor(225, 248, 255, static_cast<int>(std::lround(150 * strength))));
    rim_l.setColorAt(0.35, QColor(113, 190, 225, static_cast<int>(std::lround(85 * strength))));
    rim_l.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter.fillRect(QRectF(0, 0, edge, h), rim_l);

    QLinearGradient rim_r(w, 0, w - edge, 0);
    rim_r.setColorAt(0.0, QColor(190, 232, 255, static_cast<int>(std::lround(110 * strength))));
    rim_r.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter.fillRect(QRectF(w - edge, 0, edge, h), rim_r);

    QLinearGradient rim_t(0, 0, 0, edge);
    rim_t.setColorAt(0.0, QColor(255, 255, 255, static_cast<int>(std::lround(135 * strength))));
    rim_t.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter.fillRect(QRectF(0, 0, w, edge), rim_t);
}

HeaderLogo::HeaderLogo(const QIcon &icon, QWidget *parent) : QWidget(parent), icon_(icon) {
    setObjectName(QStringLiteral("headerLogo"));
    setFixedSize(32, 32);
    setAccessibleName(QStringLiteral("7ZLAF Studio logo"));
}

void HeaderLogo::paintEvent(QPaintEvent * /*event*/) {
    QPainter painter(this);
    icon_.paint(&painter, rect());
}

AlbumArt::AlbumArt(int size, QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("albumArt"));
    setFixedSize(size, size);
    setAccessibleName(QStringLiteral("Default 7ZLAF logo album artwork"));
    artwork = QPixmap(QStringLiteral(":/assets/default-album-art.png"));
    if (artwork.isNull()) {
        artwork = QPixmap(QStringLiteral(":/assets/7zlaf-studio-icon.png"));
    }
}

void AlbumArt::paintEvent(QPaintEvent * /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF bounds(2, 2, width() - 4, height() - 4);
    QPainterPath clip;
    clip.addRoundedRect(bounds, 3, 3);
    painter.setClipPath(clip);
    if (!artwork.isNull()) {
        painter.drawPixmap(bounds, artwork, QRectF(artwork.rect()));
    }
    painter.setClipping(false);
    painter.setPen(QPen(QColor("#526b85"), 1));
    painter.drawRoundedRect(bounds, 3, 3);
}

MiniAlbumArt::MiniAlbumArt(QWidget *parent) : AlbumArt(296, parent) {
    setMinimumSize(1, 1);
}

QSize MiniAlbumArt::sizeHint() const {
    return maximumSize();
}

SpectrumPreview::SpectrumPreview(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("spectrumPreview"));
    setMinimumSize(240, 126);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(QStringLiteral("Audio spectrum visualizer"));
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
    heights_.fill(0);
    bar_brush_ = QColor("#91bde0");
    bg_brush_ = QColor("#07121e");
}

QSize SpectrumPreview::sizeHint() const { return QSize(640, 126); }
QSize SpectrumPreview::minimumSizeHint() const { return QSize(240, 126); }

void SpectrumPreview::set_levels(const std::array<int, 15> &levels) {
    if (heights_ != levels) {
        heights_ = levels;
        update();
    }
}

void SpectrumPreview::paintEvent(QPaintEvent *event) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.fillRect(event ? event->rect() : rect(), bg_brush_);
    constexpr int padding = 12;
    constexpr int gap = 4;
    const int n = static_cast<int>(heights_.size());
    const qreal bar_w = std::max(1.0, (width() - 2.0 * padding - gap * (n - 1)) / n);
    const int usable = std::max(1, height() - 2 * padding);
    for (int i = 0; i < n; ++i) {
        const qreal x = padding + i * (bar_w + gap);
        const int bar_h = (usable * std::clamp(heights_[static_cast<size_t>(i)], 0, 100)) / 100;
        if (bar_h <= 0) continue;
        const int top = height() - padding - bar_h;
        painter.fillRect(QRectF(x, top, bar_w, bar_h), bar_brush_);
    }
}

WrappingSettingsTabs::WrappingSettingsTabs(QWidget *parent) : QWidget(parent) {
    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
    connect(group_, &QButtonGroup::idClicked, this, &WrappingSettingsTabs::setCurrentIndex);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    tab_strip_ = new QWidget(this);
    tab_strip_->setObjectName(QStringLiteral("settingsTabStrip"));
    tab_grid_ = new QGridLayout(tab_strip_);
    tab_grid_->setContentsMargins(0, 0, 0, 0);
    tab_grid_->setSpacing(0);
    tab_grid_->setSizeConstraint(QLayout::SetNoConstraint);
    layout->addWidget(tab_strip_);

    stack_ = new QStackedWidget(this);
    stack_->setObjectName(QStringLiteral("settingsPageStack"));
    layout->addWidget(stack_, 1);

    auto *next_sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Tab")), this);
    next_sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(next_sc, &QShortcut::activated, this, [this]() {
        if (count() > 0) setCurrentIndex((currentIndex() + 1) % count());
    });
    auto *prev_sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), this);
    prev_sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(prev_sc, &QShortcut::activated, this, [this]() {
        if (count() > 0) setCurrentIndex((currentIndex() + count() - 1) % count());
    });
}

int WrappingSettingsTabs::addTab(QWidget *widget, const QString &title) {
    const int index = stack_->addWidget(widget);
    auto *button = new QToolButton(tab_strip_);
    button->setObjectName(QStringLiteral("settingsTab"));
    button->setText(title);
    button->setAccessibleName(title);
    button->setCheckable(true);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    group_->addButton(button, index);
    buttons_.push_back(button);
    columns_ = 0;
    reflow_tabs();
    if (index == 0) {
        setCurrentIndex(0);
    }
    return index;
}

void WrappingSettingsTabs::reflow_tabs() {
    if (buttons_.empty()) return;
    std::vector<int> widths;
    widths.reserve(buttons_.size());
    int row_height = 28;
    for (auto *b : buttons_) {
        widths.push_back(b->sizeHint().width());
        row_height = std::max(row_height, b->sizeHint().height());
    }
    int cols = 1;
    const int max_cand = std::min(4, static_cast<int>(widths.size()));
    for (int cand = max_cand; cand >= 1; --cand) {
        int required = 0;
        for (int col = 0; col < cand; ++col) {
            int col_max = 0;
            for (size_t idx = static_cast<size_t>(col); idx < widths.size(); idx += static_cast<size_t>(cand)) {
                col_max = std::max(col_max, widths[idx]);
            }
            required += col_max;
        }
        if (required <= width()) {
            cols = cand;
            break;
        }
    }
    const int rows = (static_cast<int>(buttons_.size()) + cols - 1) / cols;
    tab_strip_->setFixedHeight(rows * row_height);
    if (cols == columns_) return;
    columns_ = cols;
    for (size_t idx = 0; idx < buttons_.size(); ++idx) {
        tab_grid_->addWidget(buttons_[idx], static_cast<int>(idx) / cols, static_cast<int>(idx) % cols);
    }
    for (int col = 0; col < 4; ++col) {
        tab_grid_->setColumnStretch(col, (col < cols) ? 1 : 0);
    }
    tab_grid_->invalidate();
    tab_strip_->updateGeometry();
}

void WrappingSettingsTabs::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    reflow_tabs();
}

void WrappingSettingsTabs::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    columns_ = 0;
    reflow_tabs();
}

int WrappingSettingsTabs::count() const { return stack_->count(); }
QWidget *WrappingSettingsTabs::widget(int index) const { return stack_->widget(index); }
QString WrappingSettingsTabs::tabText(int index) const { return buttons_[static_cast<size_t>(index)]->text(); }
int WrappingSettingsTabs::currentIndex() const { return stack_->currentIndex(); }

void WrappingSettingsTabs::setCurrentIndex(int index) {
    if (index >= 0 && index < count()) {
        stack_->setCurrentIndex(index);
        buttons_[static_cast<size_t>(index)]->setChecked(true);
    }
}

AppearanceDialog::AppearanceDialog(AppearanceOwner *owner, QWidget *parent, Qt::WindowFlags flags)
    : QDialog(parent, flags), owner_(owner) {
    if (owner_) {
        owner_->register_appearance_dialog(this);
    }
}

void AppearanceDialog::showEvent(QShowEvent *event) {
    QDialog::showEvent(event);
    if (owner_) {
        owner_->apply_dialog_appearance(this);
    }
}

void AppearanceDialog::paintEvent(QPaintEvent *event) {
    QDialog::paintEvent(event);
    if (owner_ && owner_->is_wayland_opacity()) {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(owner_->is_dark_theme() ? "#1d303e" : "#f3faff"));
    }
}

PortraitMiniPlayer::PortraitMiniPlayer(AppearanceOwner *owner, QWidget *parent)
    : AppearanceDialog(owner, parent, Qt::Window) {
    setMinimumSize(240, 480);
    resize(320, 640);
}

void PortraitMiniPlayer::resizeEvent(QResizeEvent *event) {
    AppearanceDialog::resizeEvent(event);
    if (resizing_) return;
    resizing_ = true;
    const QSize sz = event->size();
    const QSize prev = event->oldSize();
    int w = sz.width();
    if (prev.isValid() && std::abs(sz.height() - prev.height()) > 2 * std::abs(w - prev.width())) {
        w = static_cast<int>(std::lround(sz.height() / 2.0));
    }
    int screen_w = 1920;
    if (QScreen *scr = screen()) {
        const QRect avail = scr->availableGeometry();
        screen_w = std::min(avail.width(), avail.height() / 2);
    }
    w = std::max(minimumWidth(), std::min(w, screen_w));
    if (width() != w || height() != w * 2) {
        resize(w, w * 2);
    }
    if (auto *art = findChild<MiniAlbumArt *>()) {
        const int side = std::max(48, w - 24);
        art->setFixedSize(side, side);
        art->setMaximumSize(side, side);
    }
    resizing_ = false;
}

AppearanceMessageBox::AppearanceMessageBox(AppearanceOwner *owner, QWidget *parent)
    : QMessageBox(parent), owner_(owner) {
    if (owner_) {
        owner_->register_appearance_dialog(this);
    }
}

void AppearanceMessageBox::showEvent(QShowEvent *event) {
    QMessageBox::showEvent(event);
    if (owner_) {
        owner_->apply_dialog_appearance(this);
    }
}

void AppearanceMessageBox::paintEvent(QPaintEvent *event) {
    QMessageBox::paintEvent(event);
    if (owner_ && owner_->is_wayland_opacity()) {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(owner_->is_dark_theme() ? "#1d303e" : "#f3faff"));
    }
}

} // namespace zlaf::qt
