#include "steploader.h"

#include <QDebug>
#include <QMutex>

#include <STEPCAFControl_Reader.hxx>

#include <TDocStd_Document.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_ColorTool.hxx>

#include <TDF_LabelSequence.hxx>

#include <TopExp_Explorer.hxx>
#include <TopAbs_ShapeEnum.hxx>

#include <Quantity_Color.hxx>
#include <Quantity_TypeOfColor.hxx>
#include <TDataStd_Name.hxx>
#include <STEPControl_Reader.hxx>
#include <Interface_Static.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
StepLoader::StepLoader()
    : m_loaded(false)
{
}

bool StepLoader::load(const QString &fileName)
{
    m_loaded = false;
    m_shape.Nullify();
    m_freeShapes.Clear();
    m_document.Nullify();

    qDebug() << "Loading STEP file:" << fileName;

    // Configure OpenCASCADE static parameters for robust reading of complex & large CAD models
    Interface_Static::SetCVal("read.step.product.mode", "ON");
    Interface_Static::SetIVal("read.step.nonmanifold", 1);
    Interface_Static::SetIVal("read.precision.mode", 0);
    Interface_Static::SetIVal("read.step.assembly.level", 1);
    Interface_Static::SetIVal("read.surfacecurve.mode", 0); // Optimization: avoid computing 2D p-curves during file reading
    Interface_Static::SetIVal("read.stepcaf.subshapes.name", 0);

    static QMutex s_xcafMutex;
    {
        QMutexLocker locker(&s_xcafMutex);
        Handle(XCAFApp_Application) application =
                XCAFApp_Application::GetApplication();
        application->NewDocument("MDTV-XCAF", m_document);
    }
    timer.start();

    STEPCAFControl_Reader reader;
    reader.SetColorMode(true);
    reader.SetNameMode(true);
    reader.SetLayerMode(false);
    reader.SetPropsMode(false);

    QByteArray fnBytes = fileName.toUtf8();
    IFSelect_ReturnStatus status = reader.ReadFile(fnBytes.constData());

    bool xcafSuccess = false;
    if (status == IFSelect_RetDone || status == IFSelect_RetFail)
    {
        qDebug() << "STEP file read status:" << status << "in" << timer.elapsed() << "ms";
        timer.restart();

        // Transfer into document (even if return status has entity warnings, shapes are populated)
        reader.Transfer(m_document);

        qDebug() << "STEP transfer completed in" << timer.elapsed() << "ms";
        timer.restart();

        Handle(XCAFDoc_ShapeTool) shapeTool =
                XCAFDoc_DocumentTool::ShapeTool(m_document->Main());

        if (!shapeTool.IsNull())
        {
            shapeTool->GetFreeShapes(m_freeShapes);
            qDebug() << "Top-level shapes:" << m_freeShapes.Length();

            if (m_freeShapes.Length() > 0)
            {
                xcafSuccess = true;
                if (m_freeShapes.Length() == 1)
                {
                    m_shape = shapeTool->GetShape(m_freeShapes.Value(1));
                }
                else
                {
                    BRep_Builder builder;
                    TopoDS_Compound comp;
                    builder.MakeCompound(comp);
                    for (const TDF_Label &lbl : m_freeShapes)
                    {
                        TopoDS_Shape s = shapeTool->GetShape(lbl);
                        if (!s.IsNull())
                        {
                            builder.Add(comp, s);
                        }
                    }
                    m_shape = comp;
                }
            }
        }
    }
    else
    {
        qDebug() << "STEPCAFControl_Reader ReadFile returned code:" << status;
    }

    // Fallback: If XCAF failed or found 0 shapes (very common in corrupted or massive STEP files)
    if (!xcafSuccess || m_shape.IsNull())
    {
        qDebug() << "XCAF returned no shapes. Falling back to robust STEPControl_Reader...";
        timer.restart();

        STEPControl_Reader stdReader;
        IFSelect_ReturnStatus stdStatus = stdReader.ReadFile(fnBytes.constData());
        if (stdStatus == IFSelect_RetDone || stdStatus == IFSelect_RetError || stdStatus == IFSelect_RetFail)
        {
            stdReader.TransferRoots();
            m_shape = stdReader.OneShape();
            if (!m_shape.IsNull())
            {
                m_loaded = true;
                m_document.Nullify();
                qDebug() << "STEP loaded successfully via STEPControl_Reader fallback in" << timer.elapsed() << "ms";
                return true;
            }
        }
        qDebug() << "ERROR: Failed to load geometry via both XCAF and STEPControl_Reader";
        return false;
    }

    if (m_shape.IsNull())
    {
        qDebug() << "ERROR: Shape is null";
        return false;
    }

    m_loaded = true;
    qDebug() << "STEP loading completed successfully in" << timer.elapsed() << "ms";
    return true;
}

const TDF_LabelSequence &StepLoader::freeShapes() const
{
    return m_freeShapes;
}

Handle(TDocStd_Document) StepLoader::document() const{
    return m_document;
}

bool StepLoader::isLoaded() const
{
    return m_loaded;
}


const TopoDS_Shape &StepLoader::shape() const
{
    return m_shape;
}


void StepLoader::dumpXcafColors(
        const Handle(XCAFDoc_ColorTool) &colorTool)
{
    if (colorTool.IsNull())
    {
        qDebug() << "ColorTool is NULL";
        return;
    }

    qDebug() << "================================";
    qDebug() << "XCAF COLOR DIAGNOSTIC";
    qDebug() << "================================";

    TDF_LabelSequence colorLabels;

    colorTool->GetColors(colorLabels);

    qDebug()
            << "Number of XCAF color labels:"
            << colorLabels.Length();

    int colorIdx = 1;
    for (const TDF_Label &colorLabel : colorLabels)
    {
        Quantity_Color color;

        bool ok =
                colorTool->GetColor(
                    colorLabel,
                    color
                    );

        qDebug()
                << "Color label"
                << colorIdx++
                << "valid:"
                << ok;

        if (ok)
        {
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;

            color.Values(
                        r,
                        g,
                        b,
                        Quantity_TOC_RGB
                        );

            qDebug()
                    << "   RGB:"
                    << r
                    << g
                    << b;
        }
    }

    qDebug() << "================================";
}


void StepLoader::dumpXcafShapeColors(
        const Handle(XCAFDoc_ShapeTool) &shapeTool,
        const Handle(XCAFDoc_ColorTool) &colorTool,
        const TDF_Label &label,
        int level)
{
    QString indent(level * 2, ' ');

    QString name = "<unnamed>";

    Handle(TDataStd_Name) nameAttr;

    if (label.FindAttribute(
                TDataStd_Name::GetID(),
                nameAttr))
    {
        name = QString::fromUtf16(
                    reinterpret_cast<const ushort *>(
                        nameAttr->Get().ToExtString()
                        )
                    );
    }

    Quantity_Color color;

    bool surf =
            colorTool->GetColor(
                label,
                XCAFDoc_ColorSurf,
                color);

    bool gen =
            colorTool->GetColor(
                label,
                XCAFDoc_ColorGen,
                color);

    bool curv =
            colorTool->GetColor(
                label,
                XCAFDoc_ColorCurv,
                color);

    qDebug().noquote()
            << indent
            << name
            << "Surf:" << surf
            << "Gen:" << gen
            << "Curv:" << curv;

    if (surf || gen || curv)
    {
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;

        color.Values(
                    r,
                    g,
                    b,
                    Quantity_TOC_RGB);

        qDebug()
                << indent
                << "RGB:"
                << r
                << g
                << b;
    }

    if (shapeTool->IsAssembly(label))
    {
        TDF_LabelSequence components;

        shapeTool->GetComponents(
                    label,
                    components);

        for (const TDF_Label &compLbl : components)
        {
            dumpXcafShapeColors(
                        shapeTool,
                        colorTool,
                        compLbl,
                        level + 1);
        }
    }
}
