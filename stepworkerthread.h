#ifndef STEPWORKERTHREAD_H
#define STEPWORKERTHREAD_H

#include <QThread>
#include <QString>
#include <QHash>
#include <QColor>
#include <QElapsedTimer>
#include <atomic>
#include "modeltypes.h"

#include <TopoDS_Shape.hxx>
#include <TopoDS_TShape.hxx>
#include <TDocStd_Document.hxx>
#include <TDF_Label.hxx>
#include <TopLoc_Location.hxx>

class XCAFDoc_ShapeTool;
class XCAFDoc_ColorTool;

class StepWorkerThread : public QThread
{
    Q_OBJECT

public:
    StepWorkerThread(const QString &filePath,
                     const QString &modelName,
                     bool isMultiFile,
                     QObject *parent = nullptr);
    ~StepWorkerThread() override;

    void cancel();
    bool isCancelled() const { return m_cancelled.load(); }
    const ModelLoadResult &result() const { return m_result; }

signals:
    void progressUpdated(int percent, const QString &stageText);
    void loadFinished(bool success, const QString &errorMessage);

protected:
    void run() override;

private:
    void extractFromDocument(const Handle(TDocStd_Document) &document,
                             const TopoDS_Shape &rootShape,
                             double deflection);

    void processLabel(const TDF_Label &label,
                      const Handle(XCAFDoc_ShapeTool) &shapeTool,
                      const Handle(XCAFDoc_ColorTool) &colorTool,
                      bool docHasColors,
                      double deflection,
                      int level = 0,
                      const TopLoc_Location &parentLoc = TopLoc_Location());

    void extractFromShapeDirect(const TopoDS_Shape &shape, double deflection);

    void extractShapeOrBodies(const TopoDS_Shape &shape,
                              const QString &componentName,
                              const QColor &defaultColor,
                              bool hasColor,
                              bool docHasColors,
                              bool allowCompoundSplit,
                              double deflection,
                              const Handle(XCAFDoc_ShapeTool) &shapeTool,
                              const Handle(XCAFDoc_ColorTool) &colorTool,
                              const TDF_Label &label,
                              const TDF_Label &referredLabel);

    void extractShapeMesh(const TopoDS_Shape &shape,
                          const QString &componentName,
                          const QColor &defaultColor,
                          bool hasColor,
                          bool docHasColors,
                          double deflection,
                          const Handle(XCAFDoc_ShapeTool) &shapeTool = Handle(XCAFDoc_ShapeTool)(),
                          const Handle(XCAFDoc_ColorTool) &colorTool = Handle(XCAFDoc_ColorTool)(),
                          const TDF_Label &label = TDF_Label(),
                          const TDF_Label &referredLabel = TDF_Label());

    QString makeUniqueName(const QString &baseName);

    static bool getEffectiveColor(const TDF_Label &label,
                                  const TDF_Label &referredLabel,
                                  const TopoDS_Shape &shape,
                                  const Handle(XCAFDoc_ColorTool) &colorTool,
                                  bool docHasColors,
                                  QColor &color);

    static bool saveCache(const QString &sourceFilePath, const ModelLoadResult &result);

private:
    QString m_filePath;
    QString m_modelName;
    bool m_isMultiFile;
    std::atomic<bool> m_cancelled{false};
    ModelLoadResult m_result;
    QElapsedTimer m_timer;
    int m_extractedComponentCount = 0;
    QHash<QString, int> m_nameCounts;
    QHash<const TopoDS_TShape *, QHash<const TopoDS_TShape *, QColor>> m_protoFaceColorCache;
    bool m_hasMeshBounds = false;
};

#endif // STEPWORKERTHREAD_H
