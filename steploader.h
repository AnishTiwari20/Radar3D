#ifndef STEPLOADER_H
#define STEPLOADER_H

#include <QString>
#include <TopoDS_Shape.hxx>

#include <TDF_LabelSequence.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <TDocStd_Document.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <QElapsedTimer>
class TDocStd_Document;

class StepLoader
{
public:
    StepLoader();

    bool load(const QString &fileName);

    bool isLoaded() const;

    const TopoDS_Shape &shape() const;

    const TDF_LabelSequence &freeShapes() const;

    Handle(TDocStd_Document) document() const;

    void dumpXcafColors(
        const Handle(XCAFDoc_ColorTool) &colorTool
    );

    void dumpXcafShapeColors(
            const Handle(XCAFDoc_ShapeTool) &shapeTool,
            const Handle(XCAFDoc_ColorTool) &colorTool,
            const TDF_Label &label,
            int level);

private:
    TopoDS_Shape m_shape;
    bool m_loaded;
    QElapsedTimer timer;
    Handle(TDocStd_Document) m_document;
    TDF_LabelSequence m_freeShapes;

};

#endif
