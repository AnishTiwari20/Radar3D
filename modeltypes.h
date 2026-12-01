#ifndef MODELTYPES_H
#define MODELTYPES_H

#include <QString>
#include <QVector>
#include <QByteArray>
#include <QColor>
#include <QVector3D>
#include <QtGlobal>

struct ExtractedSubMesh {
    quint32 colorRgb = 0;
    bool hasCustomColor = false;
    QByteArray vertexData;
    QByteArray normalData;
    QByteArray indexData;
    quint32 indexCount = 0;
};

struct ExtractedComponent {
    QString name;
    QColor primaryColor;
    bool hasCustomColor = false;
    QVector<ExtractedSubMesh> subMeshes;
};

struct ModelLoadResult {
    bool success = false;
    bool loadedFromCache = false;
    QString errorMessage;
    QString filePath;
    QString modelName;
    double xmin = 0.0, ymin = 0.0, zmin = 0.0;
    double xmax = 0.0, ymax = 0.0, zmax = 0.0;
    QVector<ExtractedComponent> components;
    int totalTriangles = 0;
    qint64 loadTimeMs = 0;
};


//Ye jo sidebar me show hota h left side.
struct ComponentDetails {
    QString name;
    QColor color;
    bool hasCustomColor = false;
    int triangleCount = 0;
    int vertexCount = 0;
    int subMeshCount = 0;
    double minX = 0.0, minY = 0.0, minZ = 0.0;
    double maxX = 0.0, maxY = 0.0, maxZ = 0.0;
    double dimX = 0.0, dimY = 0.0, dimZ = 0.0;
    double centerX = 0.0, centerY = 0.0, centerZ = 0.0;
    QVector3D clickPoint;
    bool isValid = false;
};

struct MaterialAppearance {
    QColor diffuse;
    QColor ambient;
    QColor specular;
    float shininess = 60.0f;
};

// Returns material properties:
// - If hasCustomColor == true: retains the coded color from STEP/FBX with clean, soft shading so edges remain visible.
// - If hasCustomColor == false: applies a subtle matte-to-satin brushed-metal finish with moderate reflectivity and controlled specular.
inline MaterialAppearance getComponentMaterial(int componentIndex, const QColor &cadColor, bool hasCustomColor)
{
    MaterialAppearance mat;

    if (hasCustomColor && cadColor.isValid())
    {
        // Retain exact coded color from STEP / FBX with balanced ambient & soft controlled specular
        mat.diffuse = cadColor;

        int ambR = qBound(12, static_cast<int>(cadColor.red() * 0.45 + 10), 255);
        int ambG = qBound(12, static_cast<int>(cadColor.green() * 0.45 + 10), 255);
        int ambB = qBound(12, static_cast<int>(cadColor.blue() * 0.45 + 10), 255);
        mat.ambient = QColor(ambR, ambG, ambB);

        mat.specular = QColor(92, 92, 98);
        mat.shininess = 24.0f;
    }
    else
    {
        // Machined Brushed Aluminium / Satin Steel finish:
        // Rich dark shadow contrast (low ambient), clean silver mid-tone,
        // and silky bright satin specular bands across fillets and curved bosses.
        switch (componentIndex % 4)
        {
        case 0:
            // 1. Brushed Machined Aluminium
            mat.diffuse = QColor(184, 190, 198);
            mat.ambient = QColor(44, 48, 55);
            mat.specular = QColor(238, 242, 248);
            mat.shininess = 58.0f;
            break;
        case 1:
            // 2. Satin Stainless Steel
            mat.diffuse = QColor(194, 200, 208);
            mat.ambient = QColor(48, 52, 60);
            mat.specular = QColor(244, 248, 255);
            mat.shininess = 64.0f;
            break;
        case 2:
            // 3. Bead-Blasted Titanium
            mat.diffuse = QColor(170, 177, 186);
            mat.ambient = QColor(40, 44, 50);
            mat.specular = QColor(226, 232, 240);
            mat.shininess = 52.0f;
            break;
        case 3:
        default:
            // 4. Precision Milled Silver Alloy
            mat.diffuse = QColor(188, 194, 202);
            mat.ambient = QColor(46, 50, 57);
            mat.specular = QColor(240, 244, 250);
            mat.shininess = 60.0f;
            break;
        }
    }

    return mat;
}

#endif // MODELTYPES_H
