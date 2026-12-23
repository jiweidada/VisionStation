#include "Theme.h"
#include <QAbstractButton>
#include <QFile>
#include <QHash>
#include <QLabel>
#include <QPainter>
#include <QSet>
#include <QSvgRenderer>

namespace stationui {

// 图标随应用资源打包。预先生成常用像素尺寸，小屏和高 DPI 都用矢量原稿渲染。
QIcon icon(const QString &name, const QString &color)
{
    static QHash<QString,QIcon> cache;
    const auto key=name+color;
    if (auto it=cache.constFind(key);it!=cache.cend()) return it.value();
    QFile svg(":/station/"+name+".svg");
    if (!svg.open(QIODevice::ReadOnly)) {
        qWarning().noquote()<<"Missing application icon"<<name;
        return {};
    }
    QSvgRenderer renderer(svg.readAll().replace("currentColor",color.toLatin1()));
    QIcon result;
    for (int px : {16,18,20,24,32,36,40,48,64}) {
        QPixmap pixmap(px,px);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        renderer.render(&painter);
        painter.end();
        result.addPixmap(pixmap);
    }
    cache.insert(key,result);
    return result;
}

void decorate(QAbstractButton *button, const QString &name, const QString &color, int size)
{
    button->setIcon(icon(name,color));
    button->setIconSize({size,size});
}

QLabel *symbol(const QString &name, const QString &color, int size)
{
    auto *label=new QLabel;
    label->setFixedSize(size,size);
    label->setPixmap(icon(name,color).pixmap(QSize(size,size),label->devicePixelRatioF()));
    label->setAlignment(Qt::AlignCenter);
    return label;
}

void decorateAction(QAbstractButton *button)
{
    static const QHash<QString,QString> icons{
        {"openProfiles","layers"},{"openHistory","history"},{"openJournal","bell-ring"},
        {"manualDebug","wrench"},{"recoverBatch","rotate-ccw"},{"limits","sliders-horizontal"},
        {"enlarge","maximize-2"},{"prevSlot","chevron-left"},{"nextSlot","chevron-right"},
        {"searchHistory","search"},{"resetHistory","rotate-ccw"},{"localHistory","database"},
        {"openHistoryDb","folder-open"},{"prevPage","chevron-left"},{"nextPage","chevron-right"},
        {"historyCsv","download"},{"openReview","scan-eye"},{"backToBatches","arrow-left"},
        {"requestRecheck","refresh-cw"},{"showOriginalBatch","history"},{"logRefresh","search"},
        {"logReset","rotate-ccw"},{"logPrev","chevron-left"},{"logNext","chevron-right"},
        {"journalReview","file-search"},{"ackAlarm","check"},{"clearAlarm","circle-check"},
        {"newProfile","plus"},{"copyProfile","copy"},{"editProfile","square-pen"},
        {"restoreProfile","rotate-ccw"},{"applyProfile","check"},{"pickReference","folder-open"},
        {"runRecheck","scan-line"},{"openRecheck","file-search"},{"enterManual","hand"},{"enterAuto","cog"}
    };
    const auto id=button->objectName();
    if (!icons.contains(id)) return;
    static const QSet<QString> filled{"searchHistory","openReview","logRefresh","ackAlarm","applyProfile",
                                     "runRecheck","openRecheck","enterManual","enterAuto"};
    decorate(button,icons.value(id),filled.contains(id) ? "#FFFFFF" :
             id=="recoverBatch" ? warning : ink,16);
}

QString controls()
{
    return R"(
        QWidget {color:#0d0d0d;font:14px "Microsoft YaHei UI";}
        QWidget#station,QWidget#history,QWidget#journalWindow,QDialog#recipeWindow,QDialog#recheckWindow
            {background:#f3f3f3;}
        QFrame#header,QFrame#band {background:white;border:0;border-bottom:1px solid #e4e4e4;}
        QFrame#panel,QFrame#card {background:white;border:1px solid #e4e4e4;border-radius:14px;}
        QPushButton,QComboBox,QLineEdit,QDateTimeEdit,QSpinBox,QDoubleSpinBox {
            min-height:34px;padding:0 10px;color:#232323;background:white;border:1px solid #d9d9d9;border-radius:9px;}
        QDateTimeEdit,QSpinBox,QDoubleSpinBox {padding:0 5px;}
        QDateTimeEdit {min-width:180px;}
        QLineEdit:read-only {background:#f8f8f8;color:#484848;border-color:#ececec;}
        QComboBox,QDateTimeEdit {padding-right:6px;}
        QComboBox::drop-down,QDateTimeEdit::drop-down {border:0;width:27px;}
        QComboBox::down-arrow,QDateTimeEdit::down-arrow {image:url(:/station/chevron-down.svg);width:16px;height:16px;}
        QComboBox QAbstractItemView {background:white;outline:none;color:#0d0d0d;border:1px solid #dedede;
            padding:4px;selection-background-color:#efefef;selection-color:#171717;}
        QPushButton:hover,QComboBox:hover {background:#f4f4f4;border-color:#c4c4c4;}
        QPushButton:pressed {background:#eaeaea;}
        QLineEdit:focus,QComboBox:focus,QDateTimeEdit:focus,QPushButton:focus,QSpinBox:focus {border-color:#747474;}
        QPushButton:checked {color:#181818;background:#eeeeee;border-color:#bcbcbc;font-weight:600;}
        QPushButton[primary="true"],QPushButton#primary {
            background:#0d0d0d;color:#fff;border:1px solid #0d0d0d;font-weight:600;padding:0 16px;border-radius:17px;}
        QPushButton[primary="true"]:hover,QPushButton#primary:hover {background:#373737;border-color:#373737;}
        QPushButton[primary="true"]:pressed,QPushButton#primary:pressed {background:#000;}
        QPushButton:disabled,QComboBox:disabled,QLineEdit:disabled,QDateTimeEdit:disabled,QSpinBox:disabled {
            background:#f7f7f7;color:#919191;border-color:#e8e8e8;}
        QPushButton[primary="true"]:disabled,QPushButton#primary:disabled {background:#ededed;color:#8a8a8a;border-color:#e4e4e4;}
        QTableWidget,QTreeWidget {outline:0;background:white;alternate-background-color:#fafafa;border:0;
            selection-background-color:#ececec;selection-color:#171717;}
        QTableWidget::item {border:none;border-bottom:1px solid #efefef;padding:0 3px;}
        QTableWidget::item:hover {background:#f6f6f6;}
        QTableWidget::item:selected {background:#ededed;color:#171717;}
        QHeaderView::section {background:#f5f5f5;color:#555;font-weight:600;border:none;
            padding:8px 3px;font-size:13px;border-bottom:1px solid #eaeaea;}
        QScrollBar:vertical {width:9px;background:transparent;}
        QScrollBar::handle:vertical {background:#cfcfcf;min-height:28px;border-radius:4px;}
        QScrollBar::handle:vertical:hover {background:#adadad;}
        QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
        QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:none;}
        QProgressBar {border:0;background:#ededed;border-radius:3px;min-height:6px;max-height:6px;}
        QProgressBar::chunk {background:#242424;border-radius:3px;}
        QTabWidget::pane {border:1px solid #e4e4e4;border-radius:8px;background:white;}
        QTabBar::tab {background:transparent;padding:10px 14px;color:#606060;border-bottom:2px solid transparent;}
        QTabBar::tab:selected {border-bottom-color:#222;color:#171717;font-weight:600;}
        QTabBar::tab:hover {background:#eeeeee;}
        QPlainTextEdit {border:1px solid #e5e5e5;border-radius:10px;background:white;padding:9px;font-size:13px;}
        QToolTip {color:white;background:#252525;border:0;padding:6px;}
    )";
}
} // namespace stationui
