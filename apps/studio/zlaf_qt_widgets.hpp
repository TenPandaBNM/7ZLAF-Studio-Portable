#pragma once

#include <QBrush>
#include <QButtonGroup>
#include <QDialog>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QStackedWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace zlaf::qt {

class AppearanceOwner {
public:
    virtual ~AppearanceOwner() = default;
    virtual bool is_wayland_opacity() const = 0;
    virtual bool is_dark_theme() const = 0;
    virtual void register_appearance_dialog(QWidget *dialog) = 0;
    virtual void apply_dialog_appearance(QWidget *dialog) = 0;
};

bool windows_backdrop_supported();
QString apply_native_window_style(QWidget *widget, bool dark, std::optional<bool> mica = std::nullopt);

std::pair<QFrame *, QVBoxLayout *> make_panel();
QWidget *make_heading(const QString &text, const QString &subtitle);
QTableWidget *make_table(const QStringList &headers);

class GlassBackground : public QWidget {
    Q_OBJECT
public:
    explicit GlassBackground(QWidget *parent = nullptr);

    void set_artwork_enabled(bool enabled);
    void set_artwork(const QPixmap &artwork);
    void set_dark(bool dark);
    void set_shaft_strength(int strength);
    void set_glass_effects(int blur_radius, int edge_strength);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QImage render_background(int width, int height, qreal ratio) const;
    void paint_light_shafts(QPainter &painter, int width, int height) const;
    void paint_glass_edges(QPainter &painter, int width, int height) const;

    struct CacheKey {
        int width = -1;
        int height = -1;
        int ratio_milli = -1;
        bool dark = false;
        int blur = 0;
        qint64 art_key = 0;
        bool operator==(const CacheKey &) const = default;
    };

    int shaft_strength_ = 55;
    int blur_radius_ = 8;
    int edge_strength_ = 60;
    bool dark_ = false;
    bool artwork_enabled_ = true;
    QPixmap artwork_;
    CacheKey bg_key_{};
    QImage bg_image_;
};

class HeaderLogo : public QWidget {
    Q_OBJECT
public:
    explicit HeaderLogo(const QIcon &icon, QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QIcon icon_;
};

class AlbumArt : public QWidget {
    Q_OBJECT
public:
    explicit AlbumArt(int size = 144, QWidget *parent = nullptr);

    QPixmap artwork;

protected:
    void paintEvent(QPaintEvent *event) override;
};

class MiniAlbumArt : public AlbumArt {
    Q_OBJECT
public:
    explicit MiniAlbumArt(QWidget *parent = nullptr);
    QSize sizeHint() const override;
};

class SpectrumPreview : public QWidget {
    Q_OBJECT
public:
    explicit SpectrumPreview(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    void set_levels(const std::array<int, 15> &levels);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::array<int, 15> heights_{};
    QBrush bar_brush_;
    QBrush bg_brush_;
};

class WrappingSettingsTabs : public QWidget {
    Q_OBJECT
public:
    explicit WrappingSettingsTabs(QWidget *parent = nullptr);

    int addTab(QWidget *widget, const QString &title);
    int count() const;
    QWidget *widget(int index) const;
    QString tabText(int index) const;
    int currentIndex() const;

public slots:
    void setCurrentIndex(int index);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void reflow_tabs();

    std::vector<QToolButton *> buttons_;
    QButtonGroup *group_ = nullptr;
    QWidget *tab_strip_ = nullptr;
    QGridLayout *tab_grid_ = nullptr;
    QStackedWidget *stack_ = nullptr;
    int columns_ = 0;
};

class AppearanceDialog : public QDialog {
    Q_OBJECT
public:
    AppearanceDialog(AppearanceOwner *owner, QWidget *parent = nullptr, Qt::WindowFlags flags = Qt::Widget);

    QGraphicsOpacityEffect *opacity_effect = nullptr;

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    AppearanceOwner *owner_ = nullptr;
};

class PortraitMiniPlayer : public AppearanceDialog {
    Q_OBJECT
public:
    explicit PortraitMiniPlayer(AppearanceOwner *owner, QWidget *parent = nullptr);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    bool resizing_ = false;
};

class AppearanceMessageBox : public QMessageBox {
    Q_OBJECT
public:
    AppearanceMessageBox(AppearanceOwner *owner, QWidget *parent = nullptr);

    QGraphicsOpacityEffect *opacity_effect = nullptr;

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    AppearanceOwner *owner_ = nullptr;
};

} // namespace zlaf::qt
