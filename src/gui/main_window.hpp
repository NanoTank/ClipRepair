// SPDX-FileCopyrightText: 2026 NanoTank
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "workspace_model.hpp"
#include "preview_widgets.hpp"

#include <cliprepair/media.hpp>

#include <QFutureWatcher>
#include <QMainWindow>
#include <QProgressBar>
#include <QSettings>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <array>
#include <atomic>

class QAction;
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QDockWidget;
class QGroupBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;
class QTimer;

namespace desktop {

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    void openSource(const QString&);

protected:
    void closeEvent(QCloseEvent*) override;
    QMenu* createPopupMenu() override;

private:
    friend class GuiTest;
    struct Clip { QString name; cliprepair::MediaInfo info; };
    enum Panel { sourcePanel, groupPanel, planPanel, framePanel, logPanel, panelCount };
    enum class Job { other, preview, playback, backend, preparation, validation };
    using Cancel = std::shared_ptr<std::atomic_bool>;

    void buildMenus();
    QWidget* buildSource();
    QWidget* buildGroups();
    QWidget* buildPlan();
    QWidget* buildFrames();
    QWidget* buildLog();
    void createDocks();
    void setLocked(bool);
    void resetLayout();
    void restoreLayout();
    void saveLayout();
    void recoverWindows();
    void dockPanel(int);

    void chooseSource();
    void chooseAnalysis();
    void loadAnalysis(const QString&);
    void saveAnalysis();
    void chooseTransfer();
    void openTarget(const QString&);
    void useExactSource();
    void installClip(Clip, bool);
    void analyze();
    void invalidate();
    void refresh();
    void showMetadata();
    void showPlan();
    void showFrameDecision();
    QString frameDecision(int) const;
    void suggestProfile(const Clip&);
    void defaultDestination(bool replace);
    void settingsDialog();
    void modifyPlan();
    cliprepair::RepairRequest request() const;
    void prepare();
    void execute();
    void executeApproved();
    void validate();
    void showBinding();
    void showCommand();
    void showAudit(const cliprepair::RepairAudit&);
    void saveBinding();
    void saveAudit();
    void showPanel(Panel);
    void queuePreview();
    void preview();
    void showPreview(const cliprepair::PreviewPair&);
    void showPreview(const cliprepair::PreviewFrame* previous, const cliprepair::PreviewFrame& current);
    bool showCachedPreview(int frame);
    void updateTimelineMarkers();
    QString previewFile() const;
    std::function<std::shared_ptr<cliprepair::VideoPreview>()> previewReader() const;
    void togglePlayback();
    void stopPlayback(bool restore_center);
    void advancePlayback();
    void showPlaybackFrame(int);
    void updatePlaybackControls();
    void inspectConflict(int);
    void showConflictLinks();
    bool canResolveConflict() const;
    void updateConflictActions();
    void resolveConflict(cliprepair::ConflictAction);
    void showConflictHistory();
    void navigate(const std::vector<int>&, bool forward);
    void navigateRemovals(bool forward);
    void clearPreview();
    void cancelJob();
    void setStatus(const QString&);
    void showError(const QString&);
    void showProgress(const cliprepair::ProgressUpdate&);
    cliprepair::ProcessingProgress progress(const Cancel&, bool cancellable = false);

    template<class Work, class Complete>
    void run(const QString& title, Job category, bool cancellable, Work work, Complete complete)
    {
        if (busy)
            return;
        if (category != Job::playback)
            stopPlayback(false);
        using Value = std::invoke_result_t<Work, Cancel>;
        struct Result {
            std::optional<Value> value;
            QString error;
        };
        busy = true;
        job = category;
        cancel = std::make_shared<std::atomic_bool>(false);
        cancellation_allowed = cancellable;
        if (category != Job::preview) {
            setStatus(title);
            progress_bar->setRange(0, 0);
        }
        refresh();
        auto* watcher = new QFutureWatcher<Result>(this);
        connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher, complete, title, category] {
            auto result = watcher->result();
            watcher->deleteLater();
            const bool cancelled = cancel->load();
            busy = false;
            cancellation_allowed = false;
            if (category == Job::preview)
                pending_preview_range.reset();
            if (category == Job::playback && (cancelled || !result.value))
                stopPlayback(false);
            progress_bar->setRange(0, 100);
            progress_bar->setValue(0);
            refresh();
            if (cancelled) {
                if (category != Job::preview)
                    setStatus(tr("Operation cancelled."));
            }
            else if (!result.value)
                showError(result.error);
            else {
                if (category != Job::preview)
                    setStatus(tr("Finished: %1").arg(title));
                complete(std::move(*result.value));
            }
            if (preview_pending)
                queuePreview();
        });
        watcher->setFuture(QtConcurrent::run(&worker, [work, flag = cancel]() mutable {
            try {
                return Result{work(flag), {}};
            } catch (const std::exception& error) {
                return Result{{}, text(error.what())};
            } catch (...) {
                return Result{{}, tr("The operation failed unexpectedly.")};
            }
        }));
    }

    QSettings settings;
    QThreadPool worker;
    QTemporaryDir session;
    std::array<QDockWidget*, panelCount> docks{};
    std::array<Qt::DockWidgetArea, panelCount> areas{};
    QAction *lock_action{}, *open_action{}, *load_action{}, *save_action{}, *settings_action{};
    QWidget *output_settings{}, *transfer_settings{};
    QGroupBox *audit_box{};
    QLabel *source_path{}, *source_summary{}, *source_details{}, *selection_hint{}, *plan_state{},
        *source_rate{}, *output_rate{}, *frame_counts{}, *plan_notes{}, *plan_conflicts{}, *cadence_alternatives{}, *profile_note{}, *report_identity{},
        *previous_caption{}, *current_caption{}, *frame_decision{},
        *conflict_detail{}, *playback_range{}, *audit_summary{}, *activity{}, *cpu_status{};
    QLineEdit *destination{}, *original{}, *conflict_note{};
    QComboBox *encoder{}, *transfer_mode{}, *unverified{};
    QCheckBox *group{}, *alignment{};
    QSpinBox *quality{}, *jump_frame{}, *playback_fps{}, *playback_radius{};
    QPushButton *analyze_button{}, *transfer_button{}, *exact_button{}, *prepare_button{}, *execute_button{},
        *validate_button{}, *modify_button{}, *binding_button{}, *command_button{}, *save_binding_button{},
        *save_audit_button{}, *cancel_button{}, *keep_conflict{}, *remove_conflict{}, *reset_conflict{}, *conflict_history{};
    QToolButton *previous_button{}, *next_button{}, *previous_removal{}, *next_removal{},
        *previous_conflict{}, *next_conflict{}, *play_pause{}, *stop_playback{}, *loop_playback{};
    std::array<QPushButton*, 12> strip{};
    QPlainTextEdit* log{};
    FrameTimeline* seek{};
    PreviewImage *previous_frame{}, *current_frame{};
    QProgressBar *progress_bar{}, *selection_bar{};
    QTimer *preview_timer{}, *playback_timer{};
    QWidget* alternatives_section{};

    std::optional<Clip> source, target;
    ReportPtr report;
    std::optional<PreparedRepair> prepared;
    std::optional<cliprepair::RepairAudit> audit;
    std::optional<cliprepair::PreviewPair> displayed;
    std::shared_ptr<const std::vector<cliprepair::PreviewFrame>> preview_cache;
    std::optional<std::pair<int, int>> pending_preview_range;
    int rendered_frame = -1;
    int conflict_note_frame = -1;
    std::shared_ptr<cliprepair::VideoPreview> preview_source;
    struct PlaybackRange {
        int center, first, last;
        std::shared_ptr<const std::vector<cliprepair::PreviewFrame>> frames;
    };
    std::optional<PlaybackRange> playback;
    QString approved, default_path, review_note, preparation_failure, validation_failure;
    cliprepair::PlanVariant variant = cliprepair::PlanVariant::conservative;
    bool confirm_rate = false, confirm_phase = false, signatures = true;
    bool locked = true, busy = false, cancellation_allowed = false, preview_pending = false;
    bool resetting = false, frame_visible = false;
    unsigned threads = 0, binding_counter = 0;
    Job job = Job::other;
    Cancel cancel;
};

}
