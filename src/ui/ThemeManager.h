#pragma once

#include <QApplication>
#include <QString>

namespace sub2api {

enum class AppTheme {
    Light = 0,
    Dark = 1
};

// Sub2API 风格 QSS 主题管理器（支持浅色/深色一键切换）
class ThemeManager {
public:
    static QString buildStyleSheet(AppTheme theme);
    static void applyTheme(QApplication* app, AppTheme theme);
};

} // namespace sub2api
