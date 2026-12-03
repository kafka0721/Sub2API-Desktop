#include "ui/ThemeManager.h"

#include <QFont>

namespace sub2api {

QString ThemeManager::buildStyleSheet(AppTheme theme) {
    const bool dark = (theme == AppTheme::Dark);

    const QString bgCanvas       = dark ? QStringLiteral("#0F172A") : QStringLiteral("#F1F5F9");
    const QString bgCard         = dark ? QStringLiteral("#1E293B") : QStringLiteral("#FFFFFF");
    const QString bgCardAlt      = dark ? QStringLiteral("#162032") : QStringLiteral("#F8FAFC");
    const QString bgSidebar      = dark ? QStringLiteral("#090D16") : QStringLiteral("#0F172A");
    const QString bgTopbar       = dark ? QStringLiteral("#131C2E") : QStringLiteral("#FFFFFF");
    const QString borderCol      = dark ? QStringLiteral("#334155") : QStringLiteral("#E2E8F0");
    const QString borderSubtle   = dark ? QStringLiteral("#263449") : QStringLiteral("#EEF2F6");
    const QString textPrimary    = dark ? QStringLiteral("#F8FAFC") : QStringLiteral("#0F172A");
    const QString textSecondary  = dark ? QStringLiteral("#94A3B8") : QStringLiteral("#64748B");
    const QString inputBg        = dark ? QStringLiteral("#0F172A") : QStringLiteral("#FFFFFF");
    const QString hoverRow       = dark ? QStringLiteral("#263449") : QStringLiteral("#F1F5F9");
    const QString selectRow      = dark ? QStringLiteral("#134E4A") : QStringLiteral("#CCFBF1");
    const QString selectText     = dark ? QStringLiteral("#F0FDFA") : QStringLiteral("#0F766E");
    const QString accent         = QStringLiteral("#0D9488");
    const QString accentHover    = QStringLiteral("#0F766E");
    const QString accentLight    = dark ? QStringLiteral("#115E59") : QStringLiteral("#F0FDFA");

    return QStringLiteral(R"QSS(
* {
    font-family: "Microsoft YaHei UI", "Segoe UI", "PingFang SC", sans-serif;
    font-size: 13px;
}

QMainWindow, QDialog {
    background-color: %1;
    color: %2;
}

QWidget#CentralCanvas {
    background-color: %1;
}

/* ===== 左侧 Sub2API 风格深色导航栏 ===== */
QFrame#Sidebar {
    background-color: %3;
    border: none;
    border-right: 1px solid #1E293B;
}

QLabel#BrandTitle {
    color: #F8FAFC;
    font-size: 18px;
    font-weight: 700;
    letter-spacing: 0.5px;
}

QLabel#BrandSubtitle {
    color: #94A3B8;
    font-size: 11px;
}

QLabel#SidebarFooter {
    color: #64748B;
    font-size: 11px;
    padding: 8px 12px;
}

QPushButton.NavButton {
    background-color: transparent;
    color: #CBD5E1;
    border: none;
    border-radius: 10px;
    text-align: left;
    padding: 11px 16px;
    font-size: 13.5px;
    font-weight: 500;
}

QPushButton.NavButton:hover {
    background-color: #1E293B;
    color: #FFFFFF;
}

QPushButton.NavButton[active="true"] {
    background-color: %10;
    color: #FFFFFF;
    font-weight: 600;
}

/* ===== 顶部全局状态栏 ===== */
QFrame#TopBar {
    background-color: %4;
    border: none;
    border-bottom: 1px solid %5;
}

QLabel#PageTitle {
    color: %2;
    font-size: 16px;
    font-weight: 700;
}

/* ===== 通用卡片容器 ===== */
QFrame.Card {
    background-color: %6;
    border: 1px solid %5;
    border-radius: 12px;
}

QFrame.SubCard {
    background-color: %7;
    border: 1px solid %13;
    border-radius: 10px;
}

QLabel.CardTitle {
    color: %2;
    font-size: 14px;
    font-weight: 700;
}

QLabel.MutedText {
    color: %8;
    font-size: 12px;
}

QLabel.KpiValue {
    color: %2;
    font-size: 24px;
    font-weight: 700;
}

QLabel.KpiLabel {
    color: %8;
    font-size: 12px;
    font-weight: 500;
}

/* ===== 状态徽章 ===== */
QLabel.BadgeSuccess {
    background-color: #DCFCE7;
    color: #15803D;
    border: 1px solid #86EFAC;
    border-radius: 11px;
    padding: 3px 10px;
    font-size: 12px;
    font-weight: 600;
}

QLabel.BadgeWarning {
    background-color: #FEF3C7;
    color: #B45309;
    border: 1px solid #FCD34D;
    border-radius: 11px;
    padding: 3px 10px;
    font-size: 12px;
    font-weight: 600;
}

QLabel.BadgeDanger {
    background-color: #FFE4E6;
    color: #BE123C;
    border: 1px solid #FDA4AF;
    border-radius: 11px;
    padding: 3px 10px;
    font-size: 12px;
    font-weight: 600;
}

QLabel.BadgeNeutral {
    background-color: #E2E8F0;
    color: #475569;
    border: 1px solid #CBD5E1;
    border-radius: 11px;
    padding: 3px 10px;
    font-size: 12px;
    font-weight: 600;
}

/* ===== 按钮 ===== */
QPushButton {
    background-color: %6;
    color: %2;
    border: 1px solid %5;
    border-radius: 8px;
    padding: 6px 14px;
    font-weight: 500;
}

QPushButton:hover {
    background-color: %14;
    border-color: %10;
}

QPushButton:disabled {
    opacity: 0.5;
    color: %8;
}

QPushButton.PrimaryButton {
    background-color: %10;
    color: #FFFFFF;
    border: 1px solid %10;
    font-weight: 600;
}

QPushButton.PrimaryButton:hover {
    background-color: %11;
    border-color: %11;
}

QPushButton.DangerButton {
    background-color: #E11D48;
    color: #FFFFFF;
    border: 1px solid #E11D48;
    font-weight: 600;
}

QPushButton.DangerButton:hover {
    background-color: #BE123C;
}

QPushButton.SoftButton {
    background-color: %12;
    color: %10;
    border: 1px solid %10;
    font-weight: 600;
}

/* ===== 输入控件 ===== */
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QDateEdit, QPlainTextEdit, QTextEdit {
    background-color: %9;
    color: %2;
    border: 1px solid %5;
    border-radius: 8px;
    padding: 6px 10px;
    selection-background-color: %10;
    selection-color: #FFFFFF;
}

QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QDateEdit:focus, QPlainTextEdit:focus {
    border: 1.5px solid %10;
}

QComboBox::drop-down {
    border: none;
    width: 24px;
}

QComboBox QAbstractItemView {
    background-color: %6;
    color: %2;
    border: 1px solid %5;
    selection-background-color: %15;
    selection-color: %16;
}

/* ===== 表格控件 ===== */
QTableWidget, QTableView {
    background-color: %6;
    alternate-background-color: %7;
    color: %2;
    gridline-color: %13;
    border: 1px solid %5;
    border-radius: 10px;
    selection-background-color: %15;
    selection-color: %16;
    outline: none;
}

QTableWidget::item, QTableView::item {
    padding: 6px 8px;
    border-bottom: 1px solid %13;
}

QHeaderView::section {
    background-color: %7;
    color: %8;
    border: none;
    border-bottom: 1px solid %5;
    padding: 8px 8px;
    font-weight: 600;
    font-size: 12px;
}

/* ===== 进度条（用于令牌桶余量） ===== */
QProgressBar {
    background-color: %13;
    border: none;
    border-radius: 5px;
    height: 10px;
    text-align: center;
    font-size: 10px;
    color: %2;
}

QProgressBar::chunk {
    background-color: %10;
    border-radius: 5px;
}

/* ===== 滚动条 ===== */
QScrollArea {
    background: transparent;
    border: none;
}

QScrollBar:vertical {
    background: transparent;
    width: 8px;
    margin: 2px;
}

QScrollBar::handle:vertical {
    background: %5;
    border-radius: 4px;
    min-height: 28px;
}

QScrollBar::handle:vertical:hover {
    background: %8;
}

QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    width: 0px;
    height: 0px;
}

QCheckBox {
    spacing: 8px;
    color: %2;
}

QStatusBar {
    background-color: %4;
    color: %8;
    border-top: 1px solid %5;
    font-size: 12px;
}

QSplitter::handle {
    background-color: transparent;
    width: 8px;
    height: 8px;
}
)QSS")
        .arg(bgCanvas,      // %1
             textPrimary,   // %2
             bgSidebar,     // %3
             bgTopbar,      // %4
             borderCol,     // %5
             bgCard,        // %6
             bgCardAlt,     // %7
             textSecondary, // %8
             inputBg,       // %9
             accent,        // %10
             accentHover,   // %11
             accentLight,   // %12
             borderSubtle,  // %13
             hoverRow,      // %14
             selectRow,     // %15
             selectText);   // %16
}

void ThemeManager::applyTheme(QApplication* app, AppTheme theme) {
    if (!app) return;
    QFont font(QStringLiteral("Microsoft YaHei UI"), 9);
    app->setFont(font);
    app->setStyleSheet(buildStyleSheet(theme));
}

} // namespace sub2api
