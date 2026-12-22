// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include <QAction>
#include <QCloseEvent>
#include <QDockWidget>
#include <QGuiApplication>
#include <QMenuBar>
#include <QScreen>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTimer>

namespace desktop {
namespace {

constexpr int layout_version = 1;

class PanelDock : public QDockWidget {
public:
    using QDockWidget::QDockWidget;
    bool locked = true;

protected:
    void closeEvent(QCloseEvent* event) override
    {
        if (locked)
            event->ignore();
        else
            QDockWidget::closeEvent(event);
    }
};

bool visible_on_screen(const QRect& geometry)
{
    if (!geometry.isValid())
        return false;
    for (const auto* screen : QGuiApplication::screens()) {
        const auto visible = geometry.intersected(screen->availableGeometry());
        if (visible.width() >= std::min(120, geometry.width()) &&
            visible.height() >= std::min(64, geometry.height()))
            return true;
    }
    return false;
}

}

void MainWindow::createDocks()
{
    auto* view = new QMenu(tr("&View"), menuBar());
    menuBar()->insertMenu(menuBar()->actions().value(1), view);
    lock_action = view->addAction(tr("&Lock Layout"));
    lock_action->setObjectName("lockLayout");
    lock_action->setCheckable(true);
    connect(lock_action, &QAction::toggled, this, &MainWindow::setLocked);
    view->addSeparator();
    auto* redock = view->addMenu(tr("Dock Panel"));

    const std::array titles{tr("Source and Media"), tr("Problem Groups"), tr("Analysis and Plan"),
                            tr("Frame Inspection"), tr("Log")};
    const std::array names{"sourceDock", "groupsDock", "planDock", "framesDock", "logDock"};
    const std::array<QWidget* (MainWindow::*)(), panelCount> factories{
        &MainWindow::buildSource, &MainWindow::buildGroups, &MainWindow::buildPlan,
        &MainWindow::buildFrames, &MainWindow::buildLog};
    for (int i = 0; i < panelCount; ++i) {
        auto* dock = new PanelDock(titles[i], this);
        docks[i] = dock;
        dock->setObjectName(QLatin1String(names[i]));
        dock->setWidget((this->*factories[i])());
        auto* visibility = view->addAction(titles[i]);
        visibility->setObjectName(dock->objectName() + QStringLiteral("Visibility"));
        visibility->setCheckable(true);
        connect(visibility, &QAction::triggered, dock, &QDockWidget::setVisible);
        connect(dock, &QDockWidget::visibilityChanged, visibility, [dock, visibility] {
            visibility->setChecked(!dock->isHidden());
        });
        redock->addAction(titles[i], this, [this, i] { dockPanel(i); });
        connect(dock, &QDockWidget::dockLocationChanged, this, [this, i](Qt::DockWidgetArea area) {
            if (area != Qt::NoDockWidgetArea)
                areas[i] = area;
        });
        connect(dock, &QDockWidget::topLevelChanged, this, [this](bool) { setLocked(locked); });
    }
    connect(docks[framePanel], &QDockWidget::visibilityChanged, this, [this](bool visible) {
        frame_visible = visible;
        if (visible && preview_timer)
            queuePreview();
        else if (!visible) {
            stopPlayback(false);
            if (busy && job == Job::preview)
                cancel->store(true);
        }
    });
    view->addSeparator();
    auto* reset = view->addAction(tr("Restore Default Layout"), this, &MainWindow::resetLayout);
    reset->setObjectName("restoreLayout");
}

void MainWindow::setLocked(bool on)
{
    locked = on;
    {
        QSignalBlocker guard(lock_action);
        lock_action->setChecked(on);
    }
    for (auto* dock : docks) {
        if (!dock)
            continue;
        static_cast<PanelDock*>(dock)->locked = on;
        dock->setFeatures(on ? QDockWidget::NoDockWidgetFeatures :
            QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetClosable);
        // Keep the native floating window decoration and guard its close event.
        const bool hide_title = on && !dock->isFloating();
        if (hide_title && !dock->titleBarWidget()) {
            auto* title = new QWidget(dock);
            title->setFixedHeight(0);
            dock->setTitleBarWidget(title);
        } else if (!hide_title && dock->titleBarWidget()) {
            auto* title = dock->titleBarWidget();
            dock->setTitleBarWidget(nullptr);
            title->deleteLater();
        }
    }
    for (auto* tab_bar : findChildren<QTabBar*>()) {
        tab_bar->setMovable(!on);
        tab_bar->setElideMode(Qt::ElideNone);
    }
}

void MainWindow::resetLayout()
{
    resetting = true;
    for (auto* dock : docks) {
        dock->setFloating(false);
        removeDockWidget(dock);
    }
    addDockWidget(Qt::LeftDockWidgetArea, docks[sourcePanel]);
    splitDockWidget(docks[sourcePanel], docks[groupPanel], Qt::Vertical);
    for (auto panel : {planPanel, framePanel, logPanel})
        addDockWidget(Qt::RightDockWidgetArea, docks[panel]);
    tabifyDockWidget(docks[planPanel], docks[framePanel]);
    tabifyDockWidget(docks[planPanel], docks[logPanel]);
    for (auto* dock : docks)
        dock->show();
    resizeDocks({docks[sourcePanel], docks[planPanel]}, {280, 820}, Qt::Horizontal);
    resizeDocks({docks[sourcePanel], docks[groupPanel]}, {500, 220}, Qt::Vertical);
    docks[planPanel]->raise();
    setLocked(true);
    resetting = false;
}

void MainWindow::dockPanel(int i)
{
    auto* dock = docks[i];
    if (dock->isFloating() || dockWidgetArea(dock) == Qt::NoDockWidgetArea) {
        dock->setFloating(false);
        if (dockWidgetArea(dock) != areas[i])
            addDockWidget(areas[i], dock);
    }
    dock->show();
    dock->raise();
    setLocked(locked);
}

void MainWindow::restoreLayout()
{
    resetLayout();
    if (settings.value("layout/version").toInt() != layout_version)
        return;

    const auto geometry = settings.value("layout/geometry").toByteArray();
    const auto state = settings.value("layout/docks").toByteArray();
    if (geometry.isEmpty() || state.isEmpty() || !restoreGeometry(geometry) ||
        !restoreState(state, layout_version)) {
        resetLayout();
        return;
    }
    for (int i = 0; i < panelCount; ++i) {
        const auto stored = settings.value(QStringLiteral("layout/areas/%1").arg(i)).toInt();
        if (stored == Qt::LeftDockWidgetArea || stored == Qt::RightDockWidgetArea ||
            stored == Qt::TopDockWidgetArea || stored == Qt::BottomDockWidgetArea)
            areas[i] = static_cast<Qt::DockWidgetArea>(stored);
    }
    setLocked(settings.value("layout/locked", true).toBool());
    QTimer::singleShot(0, this, &MainWindow::recoverWindows);
}

void MainWindow::saveLayout()
{
    settings.setValue("layout/version", layout_version);
    settings.setValue("layout/geometry", saveGeometry());
    settings.setValue("layout/docks", saveState(layout_version));
    settings.setValue("layout/locked", locked);
    for (int i = 0; i < panelCount; ++i)
        settings.setValue(QStringLiteral("layout/areas/%1").arg(i), int(areas[i]));
    settings.sync();
}

void MainWindow::recoverWindows()
{
    const auto* screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    const auto bounds = screen->availableGeometry();
    if (!visible_on_screen(frameGeometry())) {
        resize(size().boundedTo(bounds.size()));
        move(bounds.center() - rect().center());
    }
    for (int i = 0; i < panelCount; ++i) {
        auto* dock = docks[i];
        if (!dock->isFloating() || visible_on_screen(dock->frameGeometry()))
            continue;
        if (QGuiApplication::platformName().startsWith("wayland")) {
            const bool hidden = dock->isHidden();
            dockPanel(i);
            if (hidden)
                dock->hide();
        } else {
            dock->resize(dock->size().boundedTo(bounds.size()));
            dock->move(bounds.center() - dock->rect().center());
        }
    }
}

void MainWindow::showPanel(Panel panel)
{
    auto* dock = docks[panel];
    dock->show();
    dock->raise();
}

QMenu* MainWindow::createPopupMenu()
{
    return locked ? nullptr : QMainWindow::createPopupMenu();
}

}
