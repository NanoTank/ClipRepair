// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include <cliprepair/version.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace desktop {
namespace {

enum class NavigationMark { frame, removal, conflict };

QToolButton* navigation_button(QWidget* parent, const QString& description, const char* name,
                               NavigationMark mark, bool forward)
{
    auto* button = new QToolButton(parent);
    button->setObjectName(QLatin1String(name));
    button->setToolTip(description);
    button->setAccessibleName(description);
    button->setAutoRaise(true);

    const QColor ink = button->palette().color(QPalette::ButtonText);
    QPixmap pixmap(48, 48);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!forward) {
        painter.translate(24, 0);
        painter.scale(-1, 1);
    }
    QPainterPath triangle;
    triangle.moveTo(4, 6);
    triangle.lineTo(13, 12);
    triangle.lineTo(4, 18);
    triangle.closeSubpath();
    painter.fillPath(triangle, ink);
    painter.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap));
    switch (mark) {
    case NavigationMark::frame:
        painter.drawLine(18, 6, 18, 18);
        break;
    case NavigationMark::removal:
        painter.drawLine(15, 9, 21, 15);
        painter.drawLine(15, 15, 21, 9);
        break;
    case NavigationMark::conflict:
        painter.drawLine(18, 7, 18, 12);
        painter.drawPoint(18, 16);
        break;
    }
    painter.end();
    button->setIcon(QIcon(pixmap));
    button->setIconSize(QSize(20, 20));
    return button;
}

class FrameStrip : public QWidget {
public:
    explicit FrameStrip(const std::array<QPushButton*, 12>& buttons) : buttons(buttons), grid(this)
    {
        grid.setContentsMargins(0, 0, 0, 0);
        arrange(int(buttons.size()));
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        const auto button_width = fontMetrics().horizontalAdvance(QStringLiteral("×? 524288")) + grid.spacing();
        const int count = width() >= button_width * int(buttons.size()) ? int(buttons.size()) : 6;
        if (count != columns)
            arrange(count);
    }

private:
    void arrange(int count)
    {
        columns = count;
        for (int i = 0; i < int(buttons.size()); ++i)
            grid.addWidget(buttons[i], i / columns, i % columns);
    }

    std::array<QPushButton*, 12> buttons;
    QGridLayout grid;
    int columns = 0;
};

QLabel* label(const QString& text = {})
{
    auto* result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return result;
}

QWidget* scroll_panel(QWidget* content)
{
    auto* area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setWidget(content);
    return area;
}

QPushButton* button(const QString& text, const char* name)
{
    auto* result = new QPushButton(text);
    result->setObjectName(QLatin1String(name));
    return result;
}

QGroupBox* section(const QString& title, QVBoxLayout* layout)
{
    auto* box = new QGroupBox(title);
    layout->addWidget(box);
    return box;
}

}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent)
{
    setObjectName(QStringLiteral("mainWindow"));
    setWindowTitle(tr("NanoTank ClipRepair %1").arg(text(cliprepair::version())));
    setDockOptions(QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    resize(1120, 780);
    worker.setMaxThreadCount(1);
    threads = std::clamp(settings.value("processing/threads", 0).toInt(), 0, 64);
    signatures = settings.value("processing/signatures", true).toBool();
    buildMenus();
    createDocks();

    activity = label();
    activity->setObjectName("activity");
    activity->setWordWrap(false);
    activity->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    cpu_status = label();
    progress_bar = new QProgressBar;
    progress_bar->setObjectName("operationProgress");
    progress_bar->setMaximumWidth(185);
    progress_bar->hide();
    cancel_button = button(tr("Cancel"), "cancelJob");
    cancel_button->hide();
    connect(cancel_button, &QPushButton::clicked, this, &MainWindow::cancelJob);
    statusBar()->addWidget(activity, 1);
    statusBar()->addPermanentWidget(progress_bar);
    statusBar()->addPermanentWidget(cancel_button);
    statusBar()->addPermanentWidget(cpu_status);

    preview_timer = new QTimer(this);
    preview_timer->setSingleShot(true);
    preview_timer->setInterval(75);
    connect(preview_timer, &QTimer::timeout, this, &MainWindow::preview);
    playback_timer = new QTimer(this);
    playback_timer->setTimerType(Qt::PreciseTimer);
    connect(playback_timer, &QTimer::timeout, this, &MainWindow::advancePlayback);
    restoreLayout();
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] {
        QTimer::singleShot(0, this, &MainWindow::recoverWindows);
    });
    refresh();
    setStatus(tr("Open a video or load a saved analysis."));
}

MainWindow::~MainWindow()
{
    if (busy && cancellation_allowed)
        cancel->store(true);
    worker.waitForDone();
}

void MainWindow::buildMenus()
{
    auto* file = menuBar()->addMenu(tr("&File"));
    auto* tools = addToolBar(tr("File actions"));
    tools->setObjectName("fileActions");
    tools->setMovable(false);
    tools->setFloatable(false);
    tools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    open_action = file->addAction(QIcon::fromTheme("document-open", style()->standardIcon(QStyle::SP_DialogOpenButton)),
                                  tr("Open &Video…"), QKeySequence::Open, this, &MainWindow::chooseSource);
    load_action = file->addAction(QIcon::fromTheme("document-import"), tr("&Load Analysis…"),
                                  QKeySequence(QStringLiteral("Ctrl+Shift+O")), this, &MainWindow::chooseAnalysis);
    save_action = file->addAction(QIcon::fromTheme("document-save", style()->standardIcon(QStyle::SP_DialogSaveButton)),
                                  tr("&Save Analysis…"), QKeySequence::Save, this, &MainWindow::saveAnalysis);
    tools->addActions({open_action, load_action, save_action});
    file->addSeparator();
    file->addAction(tr("&Quit"), QKeySequence::Quit, this, &MainWindow::close);

    auto* preferences = menuBar()->addMenu(tr("&Settings"));
    settings_action = preferences->addAction(tr("&Preferences…"), this, &MainWindow::settingsDialog);
    auto* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About ClipRepair"), this, [this] {
        QMessageBox::about(this, tr("About ClipRepair"),
                           tr("NanoTank ClipRepair %1\nLocal video analysis and guarded repair.\n"
                              "The frontend and core are licensed GPL-3.0-or-later. "
                              "The algorithm modules and plugin interface are LGPL-3.0-or-later.")
                               .arg(text(cliprepair::version())));
    });
}

QWidget* MainWindow::buildSource()
{
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    auto* heading = label(tr("Source file"));
    auto font = heading->font();
    font.setBold(true);
    heading->setFont(font);
    source_path = label();
    source_path->setObjectName("sourcePath");
    source_summary = label();
    source_summary->setObjectName("mediaSummary");
    source_details = label();
    source_details->setObjectName("mediaDetails");
    source_details->hide();
    auto* details = new QToolButton;
    details->setText(tr("Media details"));
    details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    details->setArrowType(Qt::RightArrow);
    details->setCheckable(true);
    connect(details, &QToolButton::toggled, this, [this, details](bool on) {
        details->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        source_details->setVisible(on);
    });
    layout->addWidget(heading);
    layout->addWidget(source_path);
    layout->addWidget(source_summary);
    layout->addWidget(details);
    layout->addWidget(source_details);
    layout->addStretch();
    return scroll_panel(content);
}

QWidget* MainWindow::buildGroups()
{
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    auto* heading = label(tr("Select a problem group"));
    auto font = heading->font();
    font.setBold(true);
    heading->setFont(font);
    const auto id = cliprepair::supported_problem_groups.front();
    group = new QCheckBox(tr("Duplicate frames"));
    group->setObjectName(text(id));
    group->setChecked(true);
    selection_hint = label();
    analyze_button = button(tr("Analyze"), "analyze");
    analyze_button->setIcon(QIcon::fromTheme("system-search"));
    transfer_button = button(tr("Apply Plan to Another Clip…"), "applyTransfer");
    layout->addWidget(heading);
    layout->addWidget(group);
    layout->addWidget(selection_hint);
    layout->addWidget(analyze_button);
    layout->addSpacing(8);
    layout->addWidget(transfer_button);
    layout->addStretch();
    connect(group, &QCheckBox::toggled, this, &MainWindow::invalidate);
    connect(analyze_button, &QPushButton::clicked, this, &MainWindow::analyze);
    connect(transfer_button, &QPushButton::clicked, this, &MainWindow::chooseTransfer);
    return scroll_panel(content);
}

QWidget* MainWindow::buildPlan()
{
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    auto* plan_box = section(tr("Repair plan"), layout);
    auto* plan = new QVBoxLayout(plan_box);
    plan_state = label();
    plan_state->setObjectName("planState");
    QFont heading = plan_state->font();
    heading.setBold(true);
    plan_state->setFont(heading);
    report_identity = label();
    auto* metrics = new QHBoxLayout;
    auto* input_box = new QGroupBox(tr("Input"));
    auto* output_box = new QGroupBox(tr("Proposed output"));
    source_rate = label();
    output_rate = label();
    QFont rate_font = font();
    rate_font.setPointSizeF(rate_font.pointSizeF() * 1.45);
    rate_font.setBold(true);
    source_rate->setFont(rate_font);
    output_rate->setFont(rate_font);
    (new QVBoxLayout(input_box))->addWidget(source_rate);
    (new QVBoxLayout(output_box))->addWidget(output_rate);
    metrics->addWidget(input_box, 1);
    metrics->addWidget(new QLabel(QStringLiteral("→")));
    metrics->addWidget(output_box, 1);
    frame_counts = label();
    selection_bar = new QProgressBar;
    selection_bar->setTextVisible(false);
    selection_bar->setRange(0, 100);
    selection_bar->setAccessibleName(tr("Proposed retained frame proportion"));
    selection_bar->setMaximumHeight(selection_bar->fontMetrics().height() / 2);
    plan_notes = label();
    plan_notes->setObjectName("planNotes");
    plan_conflicts = label();
    plan_conflicts->setObjectName("planConflicts");
    plan_conflicts->setTextFormat(Qt::RichText);
    plan_conflicts->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    plan_conflicts->setOpenExternalLinks(false);
    connect(plan_conflicts, &QLabel::linkActivated, this, [this](const QString& link) {
        bool ok = false;
        const auto index = link.toInt(&ok);
        if (ok)
            inspectConflict(index);
    });
    plan->addWidget(plan_state);
    plan->addWidget(report_identity);
    plan->addLayout(metrics);
    plan->addWidget(frame_counts);
    plan->addWidget(selection_bar);
    plan->addWidget(plan_conflicts);
    plan->addWidget(plan_notes);
    alternatives_section = new QWidget;
    auto* alternatives_layout = new QVBoxLayout(alternatives_section);
    alternatives_layout->setContentsMargins(0, 0, 0, 0);
    auto* alternatives_toggle = new QToolButton;
    alternatives_toggle->setText(tr("Cadence alternatives"));
    alternatives_toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    alternatives_toggle->setArrowType(Qt::RightArrow);
    alternatives_toggle->setCheckable(true);
    cadence_alternatives = label();
    cadence_alternatives->hide();
    connect(alternatives_toggle, &QToolButton::toggled, this, [this, alternatives_toggle](bool on) {
        alternatives_toggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        cadence_alternatives->setVisible(on);
    });
    alternatives_layout->addWidget(alternatives_toggle, 0, Qt::AlignLeft);
    alternatives_layout->addWidget(cadence_alternatives);
    plan->addWidget(alternatives_section);

    auto* frames_box = section(tr("Frame selection"), layout);
    auto* frames = new QVBoxLayout(frames_box);
    for (int i = 0; i < int(strip.size()); ++i) {
        strip[i] = button({}, "frameSlot");
        strip[i]->setMinimumWidth(0);
        strip[i]->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        connect(strip[i], &QPushButton::clicked, this, [this, i] {
            seek->setValue(strip[i]->property("frameIndex").toInt());
            showPanel(framePanel);
            queuePreview();
        });
    }
    frames->addWidget(new FrameStrip(strip));
    frames->addWidget(label(tr("✓ Keep   × Remove   ! Conflict   ? Unverified")));
    auto* inspect = button(tr("Inspect Frames"), "inspect");
    frames->addWidget(inspect, 0, Qt::AlignRight);
    connect(inspect, &QPushButton::clicked, this, [this] { showPanel(framePanel); queuePreview(); });

    auto* transfer_box = section(tr("Plan transfer"), layout);
    transfer_settings = transfer_box;
    auto* transfer_layout = new QFormLayout(transfer_box);
    transfer_mode = new QComboBox;
    transfer_mode->setObjectName("transferMode");
    transfer_mode->addItem(tr("Assisted structural verification"));
    transfer_mode->addItem(tr("Timeline only (operator declaration)"));
    alignment = new QCheckBox(tr("I confirm unchanged frame slots and understand the limits of timeline-only verification."));
    alignment->setObjectName("alignmentDeclaration");
    original = new QLineEdit;
    original->setReadOnly(true);
    original->setPlaceholderText(tr("Optional byte-verified original for assisted matching"));
    auto* pick_original = button(tr("Browse…"), "browseOriginal");
    auto* original_line = new QHBoxLayout;
    original_line->addWidget(original, 1);
    original_line->addWidget(pick_original);
    exact_button = button(tr("Return to Exact Source"), "returnExact");
    unverified = new QComboBox;
    unverified->setObjectName("unverifiedIntervals");
    transfer_layout->addRow(tr("Verification"), transfer_mode);
    transfer_layout->addRow(tr("Reference"), original_line);
    transfer_layout->addRow(label(tr("The derivative supplies both video and audio. Removed slots can contain intentional edits. "
                                     "Equal count and timing cannot verify visual correspondence.")));
    transfer_layout->addRow(alignment);
    transfer_layout->addRow(tr("Unverified intervals"), unverified);
    transfer_layout->addRow(exact_button);
    connect(pick_original, &QPushButton::clicked, this, [this] {
        const auto choice = QFileDialog::getOpenFileName(this, tr("Select the original reference clip"));
        if (!choice.isEmpty())
            original->setText(choice);
    });
    connect(original, &QLineEdit::textChanged, this, &MainWindow::invalidate);
    connect(transfer_mode, &QComboBox::currentIndexChanged, this, [this] {
        alignment->setChecked(false);
        invalidate();
    });
    connect(alignment, &QCheckBox::toggled, this, &MainWindow::invalidate);
    connect(exact_button, &QPushButton::clicked, this, &MainWindow::useExactSource);
    connect(unverified, &QComboBox::activated, this, [this](int i) {
        if (i > 0) {
            seek->setValue(unverified->itemData(i).toInt());
            showPanel(framePanel);
            queuePreview();
        }
    });

    auto* output = section(tr("Output settings"), layout);
    output_settings = output;
    auto* output_form = new QFormLayout(output);
    encoder = new QComboBox;
    encoder->setObjectName("encoder");
    encoder->addItem(tr("Matroska · FFV1 (PCM copy)"));
    encoder->addItem(tr("MP4 · H.264 (AAC copy)"));
    quality = new QSpinBox;
    quality->setObjectName("quality");
    quality->setRange(0, 51);
    quality->setSpecialValueText(tr("Lossless (CRF 0)"));
    quality->setPrefix(QStringLiteral("CRF "));
    destination = new QLineEdit;
    destination->setObjectName("destination");
    auto* browse = button(tr("Browse…"), "browseDestination");
    auto* destination_line = new QHBoxLayout;
    destination_line->addWidget(destination, 1);
    destination_line->addWidget(browse);
    profile_note = label();
    output_form->addRow(tr("Container and encoder"), encoder);
    output_form->addRow(tr("Quality"), quality);
    output_form->addRow(tr("Destination"), destination_line);
    output_form->addRow(profile_note);
    connect(browse, &QPushButton::clicked, this, [this] {
        const auto file = QFileDialog::getSaveFileName(this, tr("Choose a new repair destination"),
            destination->text(), encoder->currentIndex() ? tr("MP4 video (*.mp4)") : tr("Matroska video (*.mkv)"),
            nullptr, QFileDialog::DontConfirmOverwrite);
        if (!file.isEmpty())
            destination->setText(file);
    });
    connect(encoder, &QComboBox::currentIndexChanged, this, [this] {
        defaultDestination(false);
        invalidate();
    });
    connect(quality, &QSpinBox::valueChanged, this, &MainWindow::invalidate);
    connect(destination, &QLineEdit::textChanged, this, &MainWindow::invalidate);

    auto* prepare_line = new QHBoxLayout;
    prepare_line->addStretch();
    modify_button = button(tr("Modify Plan…"), "modifyPlan");
    prepare_button = button(tr("Prepare Plan"), "preparePlan");
    execute_button = button(tr("Execute Repair…"), "executeRepair");
    prepare_line->addWidget(modify_button);
    prepare_line->addWidget(prepare_button);
    prepare_line->addWidget(execute_button);
    output_form->addRow(prepare_line);
    connect(modify_button, &QPushButton::clicked, this, &MainWindow::modifyPlan);
    connect(prepare_button, &QPushButton::clicked, this, &MainWindow::prepare);
    connect(execute_button, &QPushButton::clicked, this, &MainWindow::execute);

    auto* binding_line = new QHBoxLayout;
    binding_button = button(tr("Review Binding…"), "showBinding");
    command_button = button(tr("FFmpeg Arguments…"), "showCommand");
    save_binding_button = button(tr("Save Binding…"), "saveBinding");
    binding_line->addWidget(binding_button);
    binding_line->addWidget(command_button);
    binding_line->addWidget(save_binding_button);
    binding_line->addStretch();
    output_form->addRow(binding_line);
    connect(binding_button, &QPushButton::clicked, this, &MainWindow::showBinding);
    connect(command_button, &QPushButton::clicked, this, &MainWindow::showCommand);
    connect(save_binding_button, &QPushButton::clicked, this, &MainWindow::saveBinding);

    audit_box = section(tr("Technical audit"), layout);
    auto* audit_layout = new QVBoxLayout(audit_box);
    audit_summary = label();
    audit_summary->setObjectName("auditSummary");
    audit_layout->addWidget(audit_summary);
    auto* audit_actions = new QHBoxLayout;
    save_audit_button = button(tr("Save Audit…"), "saveAudit");
    validate_button = button(tr("Validate Output"), "validateOutput");
    audit_actions->addWidget(validate_button);
    audit_actions->addWidget(save_audit_button);
    audit_actions->addStretch();
    audit_layout->addLayout(audit_actions);
    connect(validate_button, &QPushButton::clicked, this, &MainWindow::validate);
    connect(save_audit_button, &QPushButton::clicked, this, &MainWindow::saveAudit);
    layout->addStretch();
    return scroll_panel(content);
}

QWidget* MainWindow::buildFrames()
{
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    auto* images = new QHBoxLayout;
    const auto pane = [&](const QString& name, PreviewImage*& frame, QLabel*& caption) {
        auto* box = new QGroupBox(name);
        auto* column = new QVBoxLayout(box);
        frame = new PreviewImage;
        frame->setMinimumHeight(frame->fontMetrics().height() * 8);
        frame->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        frame->setBackgroundRole(QPalette::Base);
        frame->setAutoFillBackground(true);
        caption = label();
        caption->setWordWrap(false);
        caption->setAlignment(Qt::AlignTop);
        caption->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        caption->setFixedHeight(caption->fontMetrics().lineSpacing() * 2);
        column->addWidget(frame, 1);
        column->addWidget(caption);
        images->addWidget(box, 1);
    };
    pane(tr("Previous source frame"), previous_frame, previous_caption);
    pane(tr("Current source frame"), current_frame, current_caption);
    current_frame->setObjectName("currentFrame");
    previous_frame->setObjectName("previousFrame");
    layout->addLayout(images, 1);
    seek = new FrameTimeline(Qt::Horizontal);
    seek->setObjectName("frameSeek");
    seek->setAccessibleName(tr("Presentation frame index"));
    seek->setToolTip(tr("Drag the playhead. Lower ticks mark proposed removals. Upper chevrons mark conflicts."));
    seek->setRange(0, 0);
    frame_decision = label();
    frame_decision->setObjectName("frameDecision");
    frame_decision->setWordWrap(false);
    frame_decision->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    frame_decision->setFixedHeight(frame_decision->fontMetrics().lineSpacing());
    conflict_detail = label();
    conflict_detail->setObjectName("conflictDetail");
    conflict_detail->setAlignment(Qt::AlignTop);
    conflict_detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    conflict_detail->setFixedHeight(conflict_detail->fontMetrics().lineSpacing() * 3);
    layout->addWidget(seek);
    layout->addWidget(frame_decision);
    layout->addWidget(conflict_detail);
    auto* conflict_actions = new QHBoxLayout;
    keep_conflict = button(tr("Keep Frame"), "keepConflict");
    remove_conflict = button(tr("Remove Frame"), "removeConflict");
    reset_conflict = button(tr("Reset to Unresolved"), "resetConflict");
    conflict_history = button(tr("Decision History…"), "conflictHistory");
    conflict_note = new QLineEdit;
    conflict_note->setObjectName("conflictNote");
    conflict_note->setPlaceholderText(tr("Optional note"));
    conflict_note->setAccessibleName(tr("Optional conflict note"));
    conflict_note->setToolTip(tr("Optional note to save with the next decision for this frame."));
    conflict_actions->addWidget(keep_conflict);
    conflict_actions->addWidget(remove_conflict);
    conflict_actions->addWidget(reset_conflict);
    conflict_actions->addWidget(conflict_note, 1);
    conflict_actions->addWidget(conflict_history);
    layout->addLayout(conflict_actions);
    connect(keep_conflict, &QPushButton::clicked, this, [this] { resolveConflict(cliprepair::ConflictAction::keep); });
    connect(remove_conflict, &QPushButton::clicked, this, [this] { resolveConflict(cliprepair::ConflictAction::remove); });
    connect(reset_conflict, &QPushButton::clicked, this, [this] { resolveConflict(cliprepair::ConflictAction::unresolved); });
    connect(conflict_history, &QPushButton::clicked, this, &MainWindow::showConflictHistory);
    auto* navigation = new QHBoxLayout;
    navigation->setSpacing(3);
    previous_button = navigation_button(content, tr("Previous frame"), "previousFrameButton", NavigationMark::frame, false);
    next_button = navigation_button(content, tr("Next frame"), "nextFrameButton", NavigationMark::frame, true);
    previous_removal = navigation_button(content, tr("Previous proposed removal"), "previousRemoval", NavigationMark::removal, false);
    next_removal = navigation_button(content, tr("Next proposed removal"), "nextRemoval", NavigationMark::removal, true);
    previous_conflict = navigation_button(content, tr("Previous unresolved conflict"), "previousConflict", NavigationMark::conflict, false);
    next_conflict = navigation_button(content, tr("Next unresolved conflict"), "nextConflict", NavigationMark::conflict, true);
    const auto separator = [&] {
        auto* line = new QFrame;
        line->setFrameShape(QFrame::VLine);
        line->setFrameShadow(QFrame::Sunken);
        navigation->addWidget(line);
    };
    navigation->addWidget(previous_button);
    navigation->addWidget(next_button);
    separator();
    navigation->addWidget(previous_removal);
    navigation->addWidget(next_removal);
    separator();
    navigation->addWidget(previous_conflict);
    navigation->addWidget(next_conflict);
    separator();
    jump_frame = new QSpinBox;
    jump_frame->setObjectName("jumpFrame");
    jump_frame->setRange(0, 0);
    jump_frame->setKeyboardTracking(false);
    jump_frame->setToolTip(tr("Enter a zero-based frame number and press Enter to jump."));
    jump_frame->setAccessibleName(tr("Jump to frame number"));
    auto* jump_label = new QLabel(tr("Frame"));
    jump_label->setBuddy(jump_frame);
    navigation->addWidget(jump_label);
    navigation->addWidget(jump_frame);
    navigation->addStretch();
    layout->addLayout(navigation);

    auto* player = new QHBoxLayout;
    auto* controls = new QWidget;
    auto* control_bar = new QHBoxLayout(controls);
    control_bar->setContentsMargins(0, 0, 0, 0);
    control_bar->setSpacing(3);
    const auto player_button = [&](QStyle::StandardPixmap symbol, const QString& description, const char* name) {
        auto* button = new QToolButton;
        button->setObjectName(QLatin1String(name));
        button->setIcon(style()->standardIcon(symbol));
        button->setToolTip(description);
        button->setAccessibleName(description);
        button->setAutoRaise(true);
        control_bar->addWidget(button);
        return button;
    };
    play_pause = player_button(QStyle::SP_MediaPlay, tr("Play inspection range"), "playPausePreview");
    stop_playback = player_button(QStyle::SP_MediaStop, tr("Stop playback and return to the selected frame"), "stopPreviewPlayback");
    loop_playback = player_button(QStyle::SP_BrowserReload, tr("Loop the inspection range"), "loopPreviewPlayback");
    loop_playback->setIcon(QIcon::fromTheme("media-playlist-repeat", loop_playback->icon()));
    loop_playback->setCheckable(true);
    loop_playback->setChecked(true);
    player->addWidget(controls);
    playback_fps = new QSpinBox;
    playback_fps->setObjectName("previewPlaybackFps");
    playback_fps->setRange(1, 30);
    playback_fps->setValue(3);
    playback_fps->setSuffix(QStringLiteral(" FPS"));
    playback_fps->setToolTip(tr("Inspection playback speed"));
    playback_fps->setAccessibleName(playback_fps->toolTip());
    player->addWidget(playback_fps);
    playback_radius = new QSpinBox;
    playback_radius->setObjectName("previewPlaybackRadius");
    playback_radius->setRange(0, 30);
    playback_radius->setValue(5);
    playback_radius->setPrefix(QStringLiteral("± "));
    playback_radius->setSuffix(tr(" frames"));
    playback_radius->setToolTip(tr("Number of frames on each side of the selected frame"));
    playback_radius->setAccessibleName(playback_radius->toolTip());
    player->addWidget(playback_radius);
    playback_range = label();
    playback_range->setObjectName("previewPlaybackRange");
    playback_range->setWordWrap(false);
    playback_range->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    player->addWidget(playback_range, 1);
    layout->addLayout(player);

    connect(play_pause, &QToolButton::clicked, this, &MainWindow::togglePlayback);
    connect(stop_playback, &QToolButton::clicked, this, [this] { stopPlayback(true); });
    connect(playback_fps, &QSpinBox::valueChanged, this, [this](int fps) {
        if (playback_timer && playback_timer->isActive())
            playback_timer->setInterval(qRound(1000. / fps));
    });
    connect(playback_radius, &QSpinBox::valueChanged, this, &MainWindow::updatePlaybackControls);

    const auto step = [this](int direction) {
        if (seek->isEnabled())
            seek->setValue(seek->value() + direction);
    };
    connect(seek, &QSlider::valueChanged, this, [this] {
        stopPlayback(false);
        showFrameDecision();
        queuePreview();
    });
    connect(jump_frame, &QSpinBox::valueChanged, seek, &QSlider::setValue);
    connect(previous_button, &QToolButton::clicked, this, [step] { step(-1); });
    connect(next_button, &QToolButton::clicked, this, [step] { step(1); });
    connect(previous_removal, &QToolButton::clicked, this, [this] { navigateRemovals(false); });
    connect(next_removal, &QToolButton::clicked, this, [this] { navigateRemovals(true); });
    connect(previous_conflict, &QToolButton::clicked, this, [this] { if (report) navigate(report->unresolved, false); });
    connect(next_conflict, &QToolButton::clicked, this, [this] { if (report) navigate(report->unresolved, true); });
    const auto shortcut = [&](Qt::Key key, int direction) {
        auto* action = new QShortcut(QKeySequence(key), content);
        action->setContext(Qt::WidgetWithChildrenShortcut);
        connect(action, &QShortcut::activated, this, [step, direction] { step(direction); });
    };
    shortcut(Qt::Key_Comma, -1);
    shortcut(Qt::Key_Period, 1);
    return scroll_panel(content);
}

QWidget* MainWindow::buildLog()
{
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    log = new QPlainTextEdit;
    log->setObjectName("operationLog");
    log->setReadOnly(true);
    log->setMaximumBlockCount(3000);
    layout->addWidget(log, 1);
    auto* row = new QHBoxLayout;
    auto* copy = button(tr("Copy Log"), "copyLog");
    auto* save = button(tr("Save Log…"), "saveLog");
    row->addWidget(copy);
    row->addWidget(save);
    row->addStretch();
    layout->addLayout(row);
    connect(copy, &QPushButton::clicked, this, [this] { log->selectAll(); log->copy(); });
    connect(save, &QPushButton::clicked, this, [this] {
        const auto file = QFileDialog::getSaveFileName(this, tr("Save local log"), {}, tr("Text (*.txt)"),
                                                       nullptr, QFileDialog::DontConfirmOverwrite);
        if (file.isEmpty())
            return;
        const auto bytes = log->toPlainText().toUtf8();
        run(tr("Saving log"), Job::other, false, [file, bytes](const Cancel&) {
            Documents::publish(file, bytes);
            return true;
        }, [](bool) {});
    });
    return content;
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (busy) {
        if (cancellation_allowed && !cancel->load()) {
            const auto response = QMessageBox::question(this, tr("Operation in progress"),
                tr("Cancel the operation? Wait for the worker to finish before closing the window."));
            if (response == QMessageBox::Yes)
                cancelJob();
        } else {
            QMessageBox::information(this, tr("Operation in progress"),
                tr("Wait for the current operation to finish before closing the window."));
        }
        event->ignore();
        return;
    }
    saveLayout();
    event->accept();
}

}
