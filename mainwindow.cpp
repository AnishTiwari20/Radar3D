#include "mainwindow.h"
#include "radar3dview.h"
#include "stepworkerthread.h"
#include "componentpreviewwidget.h"

#include <QApplication>
#include <QMenuBar>
#include <QMenu>
#include <QToolBar>
#include <QAction>
#include <QLabel>
#include <QStatusBar>
#include <QFileDialog>
#include <QMessageBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QFileInfo>
#include <QDir>
#include <QDebug>
#include <QProgressDialog>
#include <QProgressBar>
#include <QTimer>
#include <QPushButton>
#include <QScrollArea>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPropertyAnimation>
#include <QEasingCurve>
#include <QLocale>
#include <QPixmap>
#include <QIcon>
#include <QPainter>
#include <QSvgRenderer>

static QPixmap renderSvgPixmap(const QString &resourcePath, const QSize &size)
{
    QSvgRenderer renderer(resourcePath);
    QPixmap pm(size);
    pm.fill(Qt::transparent);
    QPainter painter(&pm);
    renderer.render(&painter);
    return pm;
}

static QIcon renderSvgIcon(const QString &resourcePath, int size = 20)
{
    return QIcon(renderSvgPixmap(resourcePath, QSize(size, size)));
}

ComponentDetailsPanel::ComponentDetailsPanel(QWidget *parent)
    : QWidget(parent)
{
    setFixedWidth(0);
    hide();

    setStyleSheet(
        "ComponentDetailsPanel {"
        "   background-color: #1a1d24;"
        "   border-right: 1px solid #2d3340;"
        "}"
        "QScrollArea {"
        "   border: none;"
        "   background: transparent;"
        "}"
        "QScrollBar:vertical {"
        "   width: 6px;"
        "   background: transparent;"
        "}"
        "QScrollBar::handle:vertical {"
        "   background: #3b4252;"
        "   border-radius: 3px;"
        "}"
    );

    QVBoxLayout *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // -------------------------------------------------------------------------
    // Top Rotating 3D Component Preview (sits above the inspector sidebar)
    // -------------------------------------------------------------------------
    QFrame *previewContainer = new QFrame(this);
    previewContainer->setStyleSheet(
        "QFrame {"
        "   background-color: #161920;"
        "   border-bottom: 1px solid #2d3340;"
        "}"
    );
    QVBoxLayout *previewLayout = new QVBoxLayout(previewContainer);
    previewLayout->setContentsMargins(6, 8, 6, 8);
    previewLayout->setSpacing(6);

    QHBoxLayout *previewHeader = new QHBoxLayout();
    previewHeader->setContentsMargins(0, 0, 0, 0);
    previewHeader->setSpacing(6);

    QLabel *previewIcon = new QLabel(previewContainer);
    previewIcon->setPixmap(renderSvgPixmap(":/icons/rotate3d.svg", QSize(15, 15)));
    previewIcon->setStyleSheet("border: none; background: transparent;");

    QLabel *previewTitle = new QLabel("3D COMPONENT PREVIEW", previewContainer);
    previewTitle->setStyleSheet("color: #cbd5e1; font-size: 10px; font-weight: bold; letter-spacing: 1px; border: none; background: transparent;");

    m_closeBtn = new QPushButton(previewContainer);
    m_closeBtn->setIcon(renderSvgIcon(":/icons/close.svg", 14));
    m_closeBtn->setIconSize(QSize(14, 14));
    m_closeBtn->setFixedSize(24, 24);
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    m_closeBtn->setToolTip("Close Inspector (Deselect Part)");
    m_closeBtn->setStyleSheet(
        "QPushButton {"
        "   background: transparent;"
        "   border: none;"
        "   border-radius: 12px;"
        "}"
        "QPushButton:hover {"
        "   background-color: #2e3440;"
        "}"
    );
    connect(m_closeBtn, &QPushButton::clicked, this, &ComponentDetailsPanel::deselectRequested);

    previewHeader->addWidget(previewIcon);
    previewHeader->addWidget(previewTitle);
    previewHeader->addStretch();
    previewHeader->addWidget(m_closeBtn);

    QFrame *previewViewportFrame = new QFrame(previewContainer);
    previewViewportFrame->setStyleSheet(
        "QFrame {"
        "   background-color: #20252e;"
        "   border: 1px solid #303846;"
        "   border-radius: 6px;"
        "}"
    );
    QVBoxLayout *viewportFrameLayout = new QVBoxLayout(previewViewportFrame);
    viewportFrameLayout->setContentsMargins(2, 2, 2, 2);
    m_previewWidget = new ComponentPreviewWidget(previewViewportFrame);
    viewportFrameLayout->addWidget(m_previewWidget);

    previewLayout->addLayout(previewHeader);
    previewLayout->addWidget(previewViewportFrame);
    rootLayout->addWidget(previewContainer);

    // -------------------------------------------------------------------------
    // Shifted-Down Scrollable Sidebar (Part Inspector Details)
    // -------------------------------------------------------------------------
    QScrollArea *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    QWidget *container = new QWidget(scrollArea);
    container->setStyleSheet("background-color: #1a1d24;");
    QVBoxLayout *layout = new QVBoxLayout(container);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    // 1. Header Bar: Icon + Title
    QHBoxLayout *headerLayout = new QHBoxLayout();
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(6);

    QLabel *headerIcon = new QLabel(container);
    headerIcon->setPixmap(renderSvgPixmap(":/icons/part.svg", QSize(15, 15)));
    headerIcon->setStyleSheet("border: none; background: transparent;");

    QLabel *headerTitle = new QLabel("PART INSPECTOR", container);
    headerTitle->setStyleSheet("color: #e2e8f0; font-size: 11px; font-weight: bold; letter-spacing: 1px;");

    headerLayout->addWidget(headerIcon);
    headerLayout->addWidget(headerTitle);
    headerLayout->addStretch();
    layout->addLayout(headerLayout);

    QString cardStyle =
        "QFrame {"
        "   background-color: #222630;"
        "   border: 1px solid #303644;"
        "   border-radius: 6px;"
        "}";

    // 2. Component Name Card
    QFrame *nameCard = new QFrame(container);
    nameCard->setStyleSheet(cardStyle);
    QVBoxLayout *nameCardLayout = new QVBoxLayout(nameCard);
    nameCardLayout->setContentsMargins(10, 8, 10, 8);
    nameCardLayout->setSpacing(6);

    QLabel *nameCaption = new QLabel("SELECTED COMPONENT", nameCard);
    nameCaption->setStyleSheet("color: #7f8694; font-size: 9px; font-weight: bold; letter-spacing: 0.5px; border:none; background:transparent;");

    m_nameLabel = new QLabel("<Part Name>", nameCard);
    m_nameLabel->setWordWrap(true);
    m_nameLabel->setStyleSheet("color: #60a5fa; font-size: 12px; font-weight: bold; border:none; background:transparent;");

    QHBoxLayout *colorRow = new QHBoxLayout();
    colorRow->setContentsMargins(0, 0, 0, 0);
    colorRow->setSpacing(6);

    m_colorSwatch = new QLabel(nameCard);
    m_colorSwatch->setFixedSize(14, 14);
    m_colorSwatch->setStyleSheet("border: 1px solid #4a5263; border-radius: 2px;");

    m_colorText = new QLabel("#C4CCD8", nameCard);
    m_colorText->setStyleSheet("color: #cbd5e1; font-size: 10px; font-weight: 600; font-family: monospace; border:none; background:transparent;");

    m_materialBadge = new QLabel("Metallic Alloy", nameCard);
    m_materialBadge->setStyleSheet("background-color: #263345; color: #60a5fa; border: 1px solid #3b506d; border-radius: 3px; padding: 1px 5px; font-size: 9px; font-weight: bold;");

    colorRow->addWidget(m_colorSwatch);
    colorRow->addWidget(m_colorText);
    colorRow->addStretch();
    colorRow->addWidget(m_materialBadge);

    nameCardLayout->addWidget(nameCaption);
    nameCardLayout->addWidget(m_nameLabel);
    nameCardLayout->addLayout(colorRow);
    layout->addWidget(nameCard);

    auto makeSectionHeader = [](QWidget *parentWidget, const QString &iconPath, const QString &title) {
        QHBoxLayout *row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 2);
        row->setSpacing(5);
        QLabel *ico = new QLabel(parentWidget);
        ico->setPixmap(renderSvgPixmap(iconPath, QSize(13, 13)));
        ico->setStyleSheet("border: none; background: transparent;");
        QLabel *lbl = new QLabel(title, parentWidget);
        lbl->setStyleSheet("color: #7f8694; font-size: 9px; font-weight: bold; letter-spacing: 0.5px; border:none; background:transparent;");
        row->addWidget(ico);
        row->addWidget(lbl);
        row->addStretch();
        return row;
    };

    // 3. Dimensions Card
    QFrame *dimCard = new QFrame(container);
    dimCard->setStyleSheet(cardStyle);
    QVBoxLayout *dimCardLayout = new QVBoxLayout(dimCard);
    dimCardLayout->setContentsMargins(10, 8, 10, 8);
    dimCardLayout->setSpacing(5);
    dimCardLayout->addLayout(makeSectionHeader(dimCard, ":/icons/dimensions.svg", "BOUNDING DIMENSIONS"));

    auto addMetricRow = [dimCard](QVBoxLayout *parentLayout, const QString &label, QLabel *&valWidget) {
        QHBoxLayout *row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        QLabel *lbl = new QLabel(label, dimCard);
        lbl->setStyleSheet("color: #94a3b8; font-size: 11px; border:none; background:transparent;");
        valWidget = new QLabel("0.00 mm", dimCard);
        valWidget->setStyleSheet("color: #f1f5f9; font-size: 11px; font-weight: 600; font-family: monospace; border:none; background:transparent;");
        row->addWidget(lbl);
        row->addStretch();
        row->addWidget(valWidget);
        parentLayout->addLayout(row);
    };

    addMetricRow(dimCardLayout, "Length (X):", m_dimXVal);
    addMetricRow(dimCardLayout, "Width (Y):", m_dimYVal);
    addMetricRow(dimCardLayout, "Height (Z):", m_dimZVal);
    layout->addWidget(dimCard);

    // 4. Mesh Complexity Card
    QFrame *meshCard = new QFrame(container);
    meshCard->setStyleSheet(cardStyle);
    QVBoxLayout *meshCardLayout = new QVBoxLayout(meshCard);
    meshCardLayout->setContentsMargins(10, 8, 10, 8);
    meshCardLayout->setSpacing(5);
    meshCardLayout->addLayout(makeSectionHeader(meshCard, ":/icons/mesh.svg", "MESH STATISTICS"));

    auto addStatRow = [meshCard](QVBoxLayout *parentLayout, const QString &label, QLabel *&valWidget) {
        QHBoxLayout *row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        QLabel *lbl = new QLabel(label, meshCard);
        lbl->setStyleSheet("color: #94a3b8; font-size: 11px; border:none; background:transparent;");
        valWidget = new QLabel("0", meshCard);
        valWidget->setStyleSheet("color: #f1f5f9; font-size: 11px; font-weight: 600; font-family: monospace; border:none; background:transparent;");
        row->addWidget(lbl);
        row->addStretch();
        row->addWidget(valWidget);
        parentLayout->addLayout(row);
    };

    addStatRow(meshCardLayout, "Triangles:", m_trianglesVal);
    addStatRow(meshCardLayout, "Vertices:", m_verticesVal);
    addStatRow(meshCardLayout, "Submeshes:", m_bodiesVal);
    layout->addWidget(meshCard);

    // 5. Spatial Position Card
    QFrame *posCard = new QFrame(container);
    posCard->setStyleSheet(cardStyle);
    QVBoxLayout *posCardLayout = new QVBoxLayout(posCard);
    posCardLayout->setContentsMargins(10, 8, 10, 8);
    posCardLayout->setSpacing(5);
    posCardLayout->addLayout(makeSectionHeader(posCard, ":/icons/location.svg", "SPATIAL COORDINATES"));

    addStatRow(posCardLayout, "Center:", m_centerVal);
    addStatRow(posCardLayout, "Pick Point:", m_pickVal);
    layout->addWidget(posCard);

    // 6. Action Buttons
    m_focusBtn = new QPushButton(" Focus Camera", container);
    m_focusBtn->setIcon(renderSvgIcon(":/icons/focus.svg", 16));
    m_focusBtn->setIconSize(QSize(16, 16));
    m_focusBtn->setCursor(Qt::PointingHandCursor);
    m_focusBtn->setStyleSheet(
        "QPushButton {"
        "   background-color: #2b394e;"
        "   color: #60a5fa;"
        "   border: 1px solid #3b4e6d;"
        "   border-radius: 5px;"
        "   padding: 7px 10px;"
        "   font-size: 11px;"
        "   font-weight: 600;"
        "}"
        "QPushButton:hover {"
        "   background-color: #364864;"
        "   border-color: #4f6994;"
        "   color: #93c5fd;"
        "}"
        "QPushButton:pressed {"
        "   background-color: #222d3e;"
        "}"
    );
    connect(m_focusBtn, &QPushButton::clicked, this, [this]() {
        emit focusRequested(m_currentComponent);
    });

    m_deselectBtn = new QPushButton(" Deselect Part", container);
    m_deselectBtn->setIcon(renderSvgIcon(":/icons/close.svg", 14));
    m_deselectBtn->setIconSize(QSize(14, 14));
    m_deselectBtn->setCursor(Qt::PointingHandCursor);
    m_deselectBtn->setStyleSheet(
        "QPushButton {"
        "   background-color: #2e2626;"
        "   color: #f87171;"
        "   border: 1px solid #4a3434;"
        "   border-radius: 5px;"
        "   padding: 7px 10px;"
        "   font-size: 11px;"
        "   font-weight: 600;"
        "}"
        "QPushButton:hover {"
        "   background-color: #3d2f2f;"
        "   border-color: #634343;"
        "   color: #fca5a5;"
        "}"
        "QPushButton:pressed {"
        "   background-color: #241d1d;"
        "}"
    );
    connect(m_deselectBtn, &QPushButton::clicked, this, &ComponentDetailsPanel::deselectRequested);

    layout->addWidget(m_focusBtn);
    layout->addWidget(m_deselectBtn);
    layout->addStretch();

    scrollArea->setWidget(container);
    rootLayout->addWidget(scrollArea, 1);
}

void ComponentDetailsPanel::setPanelWidth(int w)
{
    m_panelWidth = w;
    setFixedWidth(w);
    if (w <= 0)
    {
        hide();
    }
    else if (!isVisible())
    {
        show();
    }
}

void ComponentDetailsPanel::slideIn()
{
    m_isOpen = true;
    show();
    QPropertyAnimation *anim = new QPropertyAnimation(this, "panelWidth");
    anim->setDuration(260);
    anim->setStartValue(m_panelWidth);
    anim->setEndValue(356);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ComponentDetailsPanel::slideOut()
{
    if (!m_isOpen && m_panelWidth == 0)
        return;
    m_isOpen = false;
    if (m_previewWidget)
    {
        m_previewWidget->setRotationActive(false);
    }
    QPropertyAnimation *anim = new QPropertyAnimation(this, "panelWidth");
    anim->setDuration(220);
    anim->setStartValue(m_panelWidth);
    anim->setEndValue(0);
    anim->setEasingCurve(QEasingCurve::InCubic);
    connect(anim, &QPropertyAnimation::finished, this, [this]() {
        if (m_panelWidth == 0)
            hide();
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ComponentDetailsPanel::setPreviewMeshes(const QVector<ExtractedSubMesh> &meshes)
{
    if (m_previewWidget)
    {
        m_previewWidget->setComponentMeshes(meshes);
    }
}

void ComponentDetailsPanel::clearPreview()
{
    if (m_previewWidget)
    {
        m_previewWidget->clearPreview();
    }
}

void ComponentDetailsPanel::showDetails(const ComponentDetails &details)
{
    m_currentComponent = details.name;
    m_nameLabel->setText(details.name.isEmpty() ? "<Unnamed Part>" : details.name);

    QPixmap swatch(14, 14);
    swatch.fill(details.color.isValid() ? details.color : QColor(140, 148, 160));
    m_colorSwatch->setPixmap(swatch);

    QString hexStr = details.color.isValid() ? details.color.name().toUpper() : "#8C94A0";
    m_colorText->setText(hexStr);

    if (details.hasCustomColor)
    {
        m_materialBadge->setText("CAD Native Color");
        m_materialBadge->setStyleSheet("background-color: #1b382b; color: #4ade80; border: 1px solid #2e6244; border-radius: 3px; padding: 1px 5px; font-size: 9px; font-weight: bold;");
    }
    else
    {
        m_materialBadge->setText("Machined Metallic Alloy");
        m_materialBadge->setStyleSheet("background-color: #263345; color: #60a5fa; border: 1px solid #3b506d; border-radius: 3px; padding: 1px 5px; font-size: 9px; font-weight: bold;");
    }

    m_dimXVal->setText(QString("%1 mm").arg(details.dimX, 0, 'f', 2));
    m_dimYVal->setText(QString("%1 mm").arg(details.dimY, 0, 'f', 2));
    m_dimZVal->setText(QString("%1 mm").arg(details.dimZ, 0, 'f', 2));

    m_trianglesVal->setText(QLocale().toString(details.triangleCount));
    m_verticesVal->setText(QLocale().toString(details.vertexCount));
    m_bodiesVal->setText(QString("%1 %2").arg(details.subMeshCount).arg(details.subMeshCount == 1 ? "mesh" : "meshes"));

    m_centerVal->setText(QString("(%1, %2, %3)")
                         .arg(details.centerX, 0, 'f', 1)
                         .arg(details.centerY, 0, 'f', 1)
                         .arg(details.centerZ, 0, 'f', 1));

    if (details.clickPoint.isNull())
    {
        m_pickVal->setText("Surface Center");
    }
    else
    {
        m_pickVal->setText(QString("(%1, %2, %3)")
                           .arg(details.clickPoint.x(), 0, 'f', 1)
                           .arg(details.clickPoint.y(), 0, 'f', 1)
                           .arg(details.clickPoint.z(), 0, 'f', 1));
    }
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("Radar 3D CAD Viewer");
    resize(1360, 780);
    setAcceptDrops(true);

    setStyleSheet(
        "QMainWindow { background-color: #181b22; color: #e2e8f0; }"
        "QMenuBar { background-color: #161920; color: #cbd5e1; border-bottom: 1px solid #2a303c; padding: 2px 4px; }"
        "QMenuBar::item { padding: 4px 10px; border-radius: 4px; }"
        "QMenuBar::item:selected { background-color: #252b37; color: #ffffff; }"
        "QMenu { background-color: #1e222b; color: #e2e8f0; border: 1px solid #303644; }"
        "QMenu::item { padding: 6px 22px 6px 10px; }"
        "QMenu::item:selected { background-color: #2b394e; color: #93c5fd; }"
        "QToolBar { background-color: #1b1f27; border-bottom: 1px solid #2d3340; spacing: 4px; padding: 4px 8px; }"
        "QToolButton { background-color: transparent; color: #cbd5e1; border: 1px solid transparent; border-radius: 5px; padding: 5px 9px; font-size: 12px; font-weight: 500; }"
        "QToolButton:hover { background-color: #272d3a; border-color: #384152; color: #ffffff; }"
        "QToolButton:pressed { background-color: #2b394e; border-color: #3b506d; color: #93c5fd; }"
        "QStatusBar { background-color: #161920; color: #cbd5e1; border-top: 1px solid #2a303c; padding: 2px 6px; }"
    );

    // Central Container with Left Inspector Panel and 3D View
    QWidget *centralContainer = new QWidget(this);
    QHBoxLayout *centralLayout = new QHBoxLayout(centralContainer);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);

    m_detailsPanel = new ComponentDetailsPanel(centralContainer);
    m_radar3DView = new Radar3DView(centralContainer);

    centralLayout->addWidget(m_detailsPanel);
    centralLayout->addWidget(m_radar3DView, 1);

    setCentralWidget(centralContainer);

    connect(m_radar3DView, &Radar3DView::componentSelected, this, &MainWindow::onComponentSelected);
    connect(m_radar3DView, &Radar3DView::selectionCleared, this, &MainWindow::onSelectionCleared);

    connect(m_detailsPanel, &ComponentDetailsPanel::focusRequested, m_radar3DView, &Radar3DView::focusOnComponent);
    connect(m_detailsPanel, &ComponentDetailsPanel::deselectRequested, m_radar3DView, &Radar3DView::clearSelection);

    // -------------------------------------------------------------------------
    // 1. Actions (with crisp vector SVG icons)
    // -------------------------------------------------------------------------
    QAction *openAction = new QAction(renderSvgIcon(":/icons/open.svg"), "Open 3D File(s)...", this);
    openAction->setShortcut(QKeySequence::Open);
    openAction->setStatusTip("Select one or more STEP or FBX 3D files to open (replaces current scene)");
    connect(openAction, &QAction::triggered, this, &MainWindow::openFileDialog);

    QAction *addAction = new QAction(renderSvgIcon(":/icons/add.svg"), "Add 3D File(s)...", this);
    addAction->setShortcut(QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_O));
    addAction->setStatusTip("Add more STEP or FBX 3D files to current scene without clearing");
    connect(addAction, &QAction::triggered, this, &MainWindow::addFilesDialog);

    QAction *clearAction = new QAction(renderSvgIcon(":/icons/clear.svg"), "Clear Scene", this);
    clearAction->setStatusTip("Clear all loaded 3D models from the viewport");
    connect(clearAction, &QAction::triggered, this, &MainWindow::clearScene);

    QAction *exitAction = new QAction("Exit", this);
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, &QWidget::close);

    QAction *resetViewAction = new QAction(renderSvgIcon(":/icons/fit.svg"), "Reset / Fit All", this);
    resetViewAction->setShortcut(QKeySequence(Qt::Key_F));
    resetViewAction->setStatusTip("Center and fit all loaded models in the viewport (Press 'F')");
    connect(resetViewAction, &QAction::triggered, this, &MainWindow::resetView);

    QAction *isoViewAction = new QAction(renderSvgIcon(":/icons/iso.svg"), "Isometric", this);
    isoViewAction->setShortcut(QKeySequence(Qt::Key_1));
    connect(isoViewAction, &QAction::triggered, this, &MainWindow::viewIsometric);

    QAction *topViewAction = new QAction(renderSvgIcon(":/icons/top.svg"), "Top", this);
    topViewAction->setShortcut(QKeySequence(Qt::Key_2));
    connect(topViewAction, &QAction::triggered, this, &MainWindow::viewTop);

    QAction *frontViewAction = new QAction(renderSvgIcon(":/icons/front.svg"), "Front", this);
    frontViewAction->setShortcut(QKeySequence(Qt::Key_3));
    connect(frontViewAction, &QAction::triggered, this, &MainWindow::viewFront);

    QAction *rightViewAction = new QAction(renderSvgIcon(":/icons/right.svg"), "Right", this);
    rightViewAction->setShortcut(QKeySequence(Qt::Key_4));
    connect(rightViewAction, &QAction::triggered, this, &MainWindow::viewRight);

    // -------------------------------------------------------------------------
    // 2. Menu Bar
    // -------------------------------------------------------------------------
    QMenu *fileMenu = menuBar()->addMenu("&File");
    fileMenu->addAction(openAction);
    fileMenu->addAction(addAction);
    fileMenu->addSeparator();
    fileMenu->addAction(clearAction);
    fileMenu->addSeparator();
    fileMenu->addAction(exitAction);

    QMenu *viewMenu = menuBar()->addMenu("&View");
    viewMenu->addAction(resetViewAction);
    viewMenu->addSeparator();
    viewMenu->addAction(isoViewAction);
    viewMenu->addAction(topViewAction);
    viewMenu->addAction(frontViewAction);
    viewMenu->addAction(rightViewAction);

    // -------------------------------------------------------------------------
    // 3. Toolbar
    // -------------------------------------------------------------------------
    QToolBar *toolBar = addToolBar("Main Controls");
    toolBar->setMovable(false);
    toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolBar->addAction(openAction);
    toolBar->addAction(addAction);
    toolBar->addAction(clearAction);
    toolBar->addSeparator();
    toolBar->addAction(resetViewAction);
    toolBar->addAction(isoViewAction);
    toolBar->addAction(topViewAction);
    toolBar->addAction(frontViewAction);
    toolBar->addAction(rightViewAction);

    // -------------------------------------------------------------------------
    // 4. Status Bar
    // -------------------------------------------------------------------------
    m_statusLabel = new QLabel("Ready. Please open STEP CAD model(s).", this);
    m_selectionLabel = new QLabel("Selected: None", this);
    m_shortcutsLabel = new QLabel("Left-Drag: Rotate | Middle / Shift+Left-Drag: Pan | Wheel: Zoom | Click: Select Part", this);
    m_shortcutsLabel->setStyleSheet("color: #7f848e; font-size: 11px;");

    statusBar()->addWidget(m_statusLabel, 2);
    statusBar()->addWidget(m_selectionLabel, 1);
    statusBar()->addPermanentWidget(m_shortcutsLabel);
}

MainWindow::~MainWindow()
{
    if (m_pulseTimer)
    {
        m_pulseTimer->stop();
        delete m_pulseTimer;
        m_pulseTimer = nullptr;
    }
    if (m_workerThread)
    {
        m_workerThread->disconnect(this);
        m_workerThread->cancel();
        m_workerThread->wait();
        delete m_workerThread;
        m_workerThread = nullptr;
    }
    while (!m_detachedWorkers.isEmpty())
    {
        StepWorkerThread *worker = m_detachedWorkers.takeFirst();
        if (worker)
        {
            worker->disconnect(this);
            worker->cancel();
            worker->wait();
            delete worker;
        }
    }
    if (m_progressDialog)
    {
        delete m_progressDialog;
        m_progressDialog = nullptr;
    }
}

void MainWindow::detachWorkerThread()
{
    if (!m_workerThread)
        return;

    StepWorkerThread *worker = m_workerThread;
    m_workerThread = nullptr;
    worker->disconnect(this);
    worker->cancel();

    m_detachedWorkers.append(worker);
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &QObject::destroyed, this, [this, worker]() {
        m_detachedWorkers.removeAll(worker);
    });
    if (worker->isFinished())
    {
        worker->deleteLater();
    }
}

void MainWindow::setupProgressDialog(int totalFiles)
{
    m_canceledByUser = false;
    const bool isMulti = (totalFiles > 1) || m_appendToScene;

    if (m_progressDialog)
    {
        m_progressDialog->disconnect();
        m_progressDialog->hide();
        delete m_progressDialog;
        m_progressDialog = nullptr;
    }

    m_progressDialog = new QProgressDialog(this);
    m_progressDialog->setWindowModality(Qt::WindowModal);
    m_progressDialog->setMinimumDuration(0);
    m_progressDialog->setAutoClose(false);
    m_progressDialog->setAutoReset(false);
    m_progressDialog->resize(540, 180);

    // Explicit solid background on the dialog
    m_progressDialog->setAutoFillBackground(true);

    // Sleek Modern CAD Theme with Golden-Yellow Progress Bar matching component selection!
    // NOTE: Explicit background on QLabel guarantees previous text is completely erased on every update
    m_progressDialog->setStyleSheet(
        "QProgressDialog {"
        "   background-color: #21252b;"
        "   color: #e0e0e0;"
        "   font-family: sans-serif;"
        "}"
        "QLabel {"
        "   color: #e6edf3;"
        "   background-color: #21252b;"
        "   font-size: 13px;"
        "   padding: 4px 0px;"
        "}"
        "QProgressBar {"
        "   border: 1px solid #4b5263;"
        "   border-radius: 6px;"
        "   text-align: center;"
        "   background-color: #181a1f;"
        "   color: #ffffff;"
        "   font-weight: bold;"
        "   font-size: 12px;"
        "   height: 26px;"
        "}"
        "QProgressBar::chunk {"
        "   background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #2563eb, stop:0.5 #38bdf8, stop:1 #60a5fa);"
        "   border-radius: 5px;"
        "}"
        "QPushButton {"
        "   background-color: #3b404d;"
        "   color: #ffffff;"
        "   border: 1px solid #5c6370;"
        "   border-radius: 5px;"
        "   font-weight: bold;"
        "   padding: 6px 20px;"
        "   min-width: 80px;"
        "}"
        "QPushButton:hover {"
        "   background-color: #4b5263;"
        "   border-color: #38bdf8;"
        "}"
        "QPushButton:pressed {"
        "   background-color: #282c34;"
        "}"
    );

    QLabel *lbl = m_progressDialog->findChild<QLabel *>();
    if (lbl)
    {
        lbl->setTextFormat(Qt::RichText);
        lbl->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }

    connect(m_progressDialog, &QProgressDialog::canceled, this, &MainWindow::onProgressCanceled);

    m_progressDialog->reset();
    m_progressDialog->setWindowTitle(isMulti ? QString("Loading %1 3D CAD Models").arg(totalFiles)
                                            : "Loading 3D CAD Model");
    m_progressDialog->setRange(0, 100);
    m_progressDialog->setValue(0);

    if (this->isVisible())
    {
        int cx = this->geometry().center().x() - m_progressDialog->width() / 2;
        int cy = this->geometry().center().y() - m_progressDialog->height() / 2;
        m_progressDialog->move(cx, cy);
    }

    m_progressDialog->show();
    m_progressDialog->raise();
    m_progressDialog->activateWindow();
    m_progressDialog->repaint();
    qApp->processEvents(QEventLoop::AllEvents);

    QApplication::setOverrideCursor(Qt::WaitCursor);
}

bool MainWindow::loadStepFile(const QString &filePath, bool appendToScene)
{
    return loadStepFiles(QStringList() << filePath, appendToScene);
}

bool MainWindow::loadStepFiles(const QStringList &filePaths, bool appendToScene)
{
    if (filePaths.isEmpty())
        return false;

    QStringList validFiles;
    for (const QString &path : filePaths)
    {
        if (!path.isEmpty() && QFileInfo::exists(path))
        {
            validFiles.append(path);
        }
    }

    if (validFiles.isEmpty())
    {
        QMessageBox::warning(this, "Files Not Found", "None of the selected files could be found.");
        return false;
    }

    m_filesToLoad = validFiles;
    m_currentFileIndex = 0;
    m_appendToScene = appendToScene;
    m_loadedCount = 0;
    m_cacheHitCount = 0;

    if (!appendToScene && m_detailsPanel && m_detailsPanel->isOpen())
    {
        m_detailsPanel->slideOut();
    }

    setupProgressDialog(validFiles.size());
    processNextFileInQueue();
    return true;
}

void MainWindow::processNextFileInQueue()
{
    if (m_currentFileIndex >= m_filesToLoad.size())
    {
        finishLoadingQueue();
        return;
    }

    if (m_canceledByUser)
    {
        onProgressCanceled();
        return;
    }

    const QString &filePath = m_filesToLoad.at(m_currentFileIndex);
    QFileInfo fi(filePath);
    double sizeMb = fi.size() / (1024.0 * 1024.0);
    const int totalFiles = m_filesToLoad.size();
    const bool isMulti = (totalFiles > 1) || m_appendToScene;
    bool clearSceneFirst = (!m_appendToScene && m_currentFileIndex == 0);

    const int basePercent = (m_currentFileIndex * 100) / totalFiles;
    const int nextPercent = ((m_currentFileIndex + 1) * 100) / totalFiles;

    QString fileTitle = QString("<b>File %1 of %2:</b> %3 (%4 MB)")
                            .arg(m_currentFileIndex + 1)
                            .arg(totalFiles)
                            .arg(fi.fileName())
                            .arg(sizeMb, 0, 'f', 1);

    m_progressDialog->setLabelText(fileTitle + "<br><span style='color:#abb2bf;'>⚡ Checking fast radar cache...</span>");
    m_progressDialog->setValue(basePercent);
    m_progressDialog->repaint();
    qApp->processEvents(QEventLoop::ExcludeUserInputEvents);

    // Progress callback for responsive Qt3D scene population (pumps GUI events and updates progress bar)
    auto populateProgressCb = [this, basePercent, nextPercent, fileTitle](int current, int total) {
        if (!m_progressDialog)
            return;
        int pct = (total > 0) ? (current * 100 / total) : 100;
        int scaled = basePercent + (pct * (nextPercent - basePercent)) / 100;
        m_progressDialog->setValue(scaled);
        m_progressDialog->setLabelText(fileTitle + QString("<br><span style='color:#61afef;'>⚡ Building 3D Scene: %1 of %2 components (%3%)...</span>")
                                        .arg(current).arg(total).arg(pct));
        qApp->processEvents(QEventLoop::ExcludeUserInputEvents);
    };

    // 1. Try loading from fast cache (< 0.5 second)
    if (m_radar3DView->loadFromCache(filePath, clearSceneFirst, isMulti, populateProgressCb))
    {
        m_cacheHitCount++;
        m_loadedCount++;
        m_totalModelsLoaded++;
        m_currentFilePath = filePath;

        m_currentFileIndex++;
        if (m_currentFileIndex >= m_filesToLoad.size())
        {
            finishLoadingQueue();
        }
        else
        {
            m_progressDialog->setValue(nextPercent);
            QTimer::singleShot(10, this, &MainWindow::processNextFileInQueue);
        }
        return;
    }

    // 2. Cache miss: Launch non-blocking background StepWorkerThread!
    m_progressDialog->setLabelText(fileTitle + "<br><span style='color:#e5c07b;'>⚡ Reading CAD geometry in background thread...</span>");
    m_progressDialog->repaint();
    qApp->processEvents(QEventLoop::ExcludeUserInputEvents);

    m_workerThread = new StepWorkerThread(filePath, fi.fileName(), isMulti, this);

    connect(m_workerThread, &StepWorkerThread::progressUpdated, this,
            [this, basePercent, nextPercent, fileTitle](int percent, const QString &stageText) {
        if (!m_progressDialog)
            return;
        int scaled = basePercent + (percent * (nextPercent - basePercent)) / 100;
        m_progressDialog->setValue(scaled);
        m_progressDialog->setLabelText(fileTitle + "<br><span style='color:#61afef;'>" + stageText + "</span>");
    });

    connect(m_workerThread, &StepWorkerThread::loadFinished, this,
            [this, filePath, clearSceneFirst, isMulti, nextPercent, populateProgressCb](bool success, const QString &errorMessage) {
        if (m_pulseTimer)
        {
            m_pulseTimer->stop();
        }

        if (m_canceledByUser)
        {
            detachWorkerThread();
            onProgressCanceled();
            return;
        }

        if (success && m_workerThread)
        {
            // Rapidly populate Qt3D scene on the main thread with responsiveness callback
            m_radar3DView->applyLoadedModel(m_workerThread->result(), clearSceneFirst, isMulti, populateProgressCb);
            m_loadedCount++;
            m_totalModelsLoaded++;
            m_currentFilePath = filePath;
        }
        else if (!errorMessage.isEmpty())
        {
            qWarning() << "Failed to load model:" << errorMessage;
        }

        detachWorkerThread();

        m_currentFileIndex++;
        if (m_currentFileIndex >= m_filesToLoad.size())
        {
            finishLoadingQueue();
        }
        else
        {
            if (m_progressDialog)
            {
                m_progressDialog->setValue(nextPercent);
            }
            QTimer::singleShot(10, this, &MainWindow::processNextFileInQueue);
        }
    });

    m_workerThread->start();
}

void MainWindow::finishLoadingQueue()
{
    if (m_pulseTimer)
    {
        m_pulseTimer->stop();
    }

    if (m_workerThread)
    {
        m_workerThread->disconnect(this);
    }

    if (m_progressDialog)
    {
        m_progressDialog->disconnect();
        m_progressDialog->hide();
        delete m_progressDialog;
        m_progressDialog = nullptr;
    }

    qApp->processEvents(QEventLoop::AllEvents);
    QApplication::restoreOverrideCursor();

    if (m_loadedCount > 0)
    {
        m_radar3DView->fitToAllLoaded();

        const bool isMulti = (m_totalModelsLoaded > 1);
        if (isMulti)
        {
            setWindowTitle(QString("Radar 3D STEP Viewer - %1 Models Loaded").arg(m_totalModelsLoaded));
            m_statusLabel->setText(QString("✅ Loaded %1 Models (%2 from cache) | Total Parts: %3 | Triangles: %4")
                                   .arg(m_totalModelsLoaded)
                                   .arg(m_cacheHitCount)
                                   .arg(m_radar3DView->componentCount())
                                   .arg(m_radar3DView->triangleCount()));
        }
        else
        {
            QFileInfo fi(m_currentFilePath);
            setWindowTitle("Radar 3D STEP Viewer - " + fi.fileName() + (m_cacheHitCount > 0 ? " [Fast Cache]" : ""));
            m_statusLabel->setText(QString("%1%2 | Parts: %3 | Triangles: %4")
                                   .arg(m_cacheHitCount > 0 ? "⚡ Loaded from Cache in <0.5s: " : "File: ")
                                   .arg(fi.fileName())
                                   .arg(m_radar3DView->componentCount())
                                   .arg(m_radar3DView->triangleCount()));
        }
        m_selectionLabel->setText("Selected: None");
    }
    else
    {
        m_statusLabel->setText("No models could be loaded.");
    }
}

void MainWindow::onProgressCanceled()
{
    m_canceledByUser = true;

    if (m_pulseTimer)
    {
        m_pulseTimer->stop();
    }

    detachWorkerThread();

    if (m_progressDialog)
    {
        m_progressDialog->disconnect();
        m_progressDialog->hide();
        delete m_progressDialog;
        m_progressDialog = nullptr;
    }

    qApp->processEvents(QEventLoop::AllEvents);
    QApplication::restoreOverrideCursor();
    m_statusLabel->setText("Loading canceled by user.");
}

void MainWindow::openFileDialog()
{
    QString initialDir;
    QStringList candidates;
    if (!m_currentFilePath.isEmpty())
        candidates << QFileInfo(m_currentFilePath).absolutePath();

    candidates << "/mnt/hgfs/VM_SHARED-2/3D_Model/STEP"
               << "/mnt/hgfs/VM_SHARED/3D_Model/STEP"
               << "/mnt/hgfs/VM_SHARED/STEP"
               << "D:/VM_SHARED/3D_Model/STEP"
               << "D:/VM_SHARED/3D_Model_Previous/STEP"
               << QDir::currentPath() + "/../STEP"
               << QDir::currentPath() + "/STEP"
               << QDir::currentPath()
               << QDir::homePath();

    for (const QString &cand : candidates)
    {
        if (QDir(cand).exists())
        {
            initialDir = cand;
            break;
        }
    }

    if (initialDir.isEmpty())
        initialDir = QDir::currentPath();

    QFileDialog dialog(this, "Open 3D CAD / Asset File(s)", initialDir,
                       "All Supported 3D Files (*.stp *.step *.STP *.STEP *.fbx *.FBX);;STEP CAD Files (*.stp *.step *.STP *.STEP);;FBX 3D Files (*.fbx *.FBX);;All Files (*)");
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setFileMode(QFileDialog::ExistingFiles);
    dialog.setViewMode(QFileDialog::Detail);

    if (dialog.exec() == QDialog::Accepted)
    {
        QStringList files = dialog.selectedFiles();
        if (!files.isEmpty())
        {
            m_totalModelsLoaded = 0;
            loadStepFiles(files, false);
        }
    }
}

void MainWindow::addFilesDialog()
{
    QString initialDir;
    if (!m_currentFilePath.isEmpty())
        initialDir = QFileInfo(m_currentFilePath).absolutePath();
    else
        initialDir = QDir::currentPath();

    QFileDialog dialog(this, "Add 3D CAD / Asset File(s) to Scene", initialDir,
                       "All Supported 3D Files (*.stp *.step *.STP *.STEP *.fbx *.FBX);;STEP CAD Files (*.stp *.step *.STP *.STEP);;FBX 3D Files (*.fbx *.FBX);;All Files (*)");
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setFileMode(QFileDialog::ExistingFiles);
    dialog.setViewMode(QFileDialog::Detail);

    if (dialog.exec() == QDialog::Accepted)
    {
        QStringList files = dialog.selectedFiles();
        if (!files.isEmpty())
        {
            loadStepFiles(files, true);
        }
    }
}

void MainWindow::clearScene()
{
    if (m_detailsPanel)
    {
        m_detailsPanel->clearPreview();
        if (m_detailsPanel->isOpen())
        {
            m_detailsPanel->slideOut();
        }
    }

    detachWorkerThread();

    m_radar3DView->clearScene();
    m_currentFilePath.clear();
    m_totalModelsLoaded = 0;
    setWindowTitle("Radar 3D STEP Viewer");
    m_statusLabel->setText("Scene cleared. Please open STEP CAD model(s).");
    m_selectionLabel->setText("Selected: None");
}

void MainWindow::resetView()
{
    m_radar3DView->fitToAllLoaded();
}

void MainWindow::viewIsometric()
{
    m_radar3DView->viewIsometric();
}

void MainWindow::viewTop()
{
    m_radar3DView->viewTop();
}

void MainWindow::viewFront()
{
    m_radar3DView->viewFront();
}

void MainWindow::viewRight()
{
    m_radar3DView->viewRight();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    QStringList localPaths;
    for (const QUrl &url : urls)
    {
        QString localPath = url.toLocalFile();
        if (localPath.endsWith(".stp", Qt::CaseInsensitive) ||
            localPath.endsWith(".step", Qt::CaseInsensitive) ||
            localPath.endsWith(".fbx", Qt::CaseInsensitive))
        {
            localPaths.append(localPath);
        }
    }
    if (!localPaths.isEmpty())
    {
        m_totalModelsLoaded = 0;
        loadStepFiles(localPaths, false);
        event->acceptProposedAction();
    }
}

void MainWindow::onComponentSelected(const QString &name, const QVector3D &worldPoint)
{
    m_selectionLabel->setText("Selected: <b style='color:#60a5fa;'>" + name + "</b>");

    ComponentDetails details = m_radar3DView->getComponentDetails(name, worldPoint);
    if (details.isValid)
    {
        m_detailsPanel->showDetails(details);
        m_detailsPanel->setPreviewMeshes(m_radar3DView->getComponentPreviewMeshes(name));
        if (!m_detailsPanel->isOpen())
        {
            m_detailsPanel->slideIn();
        }
    }
}

void MainWindow::onSelectionCleared()
{
    m_selectionLabel->setText("Selected: None");
    if (m_detailsPanel)
    {
        m_detailsPanel->clearPreview();
        if (m_detailsPanel->isOpen())
        {
            m_detailsPanel->slideOut();
        }
    }
}
