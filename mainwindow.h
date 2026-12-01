#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector3D>
#include <QWidget>
#include "modeltypes.h"

class Radar3DView;
class ComponentPreviewWidget;
class StepWorkerThread;
class QLabel;
class QPushButton;
class QProgressDialog;
class QTimer;
class QDragEnterEvent;
class QDropEvent;

class ComponentDetailsPanel : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(int panelWidth READ panelWidth WRITE setPanelWidth)

public:
    explicit ComponentDetailsPanel(QWidget *parent = nullptr);

    int panelWidth() const { return m_panelWidth; }
    void setPanelWidth(int w);

    void showDetails(const ComponentDetails &details);
    void setPreviewMeshes(const QVector<ExtractedSubMesh> &meshes);
    void clearPreview();
    void slideIn();
    void slideOut();
    bool isOpen() const { return m_isOpen; }
    QString currentComponent() const { return m_currentComponent; }

signals:
    void focusRequested(const QString &componentName);
    void deselectRequested();

private:
    int m_panelWidth = 0;
    bool m_isOpen = false;
    QString m_currentComponent;

    ComponentPreviewWidget *m_previewWidget = nullptr;

    QLabel *m_nameLabel = nullptr;
    QLabel *m_colorSwatch = nullptr;
    QLabel *m_colorText = nullptr;
    QLabel *m_materialBadge = nullptr;

    QLabel *m_dimXVal = nullptr;
    QLabel *m_dimYVal = nullptr;
    QLabel *m_dimZVal = nullptr;

    QLabel *m_trianglesVal = nullptr;
    QLabel *m_verticesVal = nullptr;
    QLabel *m_bodiesVal = nullptr;

    QLabel *m_centerVal = nullptr;
    QLabel *m_pickVal = nullptr;

    QPushButton *m_focusBtn = nullptr;
    QPushButton *m_deselectBtn = nullptr;
    QPushButton *m_closeBtn = nullptr;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    Radar3DView *radar3DView() const { return m_radar3DView; }
    bool loadStepFile(const QString &filePath, bool appendToScene = false);
    bool loadStepFiles(const QStringList &filePaths, bool appendToScene = false);

public slots:
    void openFileDialog();
    void addFilesDialog();
    void clearScene();
    void resetView();
    void viewIsometric();
    void viewTop();
    void viewFront();
    void viewRight();

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void onComponentSelected(const QString &name, const QVector3D &worldPoint);
    void onSelectionCleared();
    void processNextFileInQueue();
    void finishLoadingQueue();
    void onProgressCanceled();

private:
    void setupProgressDialog(int totalFiles);
    void detachWorkerThread();

private:
    Radar3DView *m_radar3DView = nullptr;
    ComponentDetailsPanel *m_detailsPanel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_selectionLabel = nullptr;
    QLabel *m_shortcutsLabel = nullptr;

    QString m_currentFilePath;

    // Asynchronous background queue management
    StepWorkerThread *m_workerThread = nullptr;
    QList<StepWorkerThread *> m_detachedWorkers;
    QProgressDialog *m_progressDialog = nullptr;
    QTimer *m_pulseTimer = nullptr;
    QStringList m_filesToLoad;
    int m_currentFileIndex = 0;
    bool m_appendToScene = false;
    int m_loadedCount = 0;
    int m_cacheHitCount = 0;
    int m_totalModelsLoaded = 0;
    int m_pulseValue = 0;
    bool m_canceledByUser = false;
    QString m_lastErrorMessage;
};

#endif // MAINWINDOW_H
