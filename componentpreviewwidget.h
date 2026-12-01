#ifndef COMPONENTPREVIEWWIDGET_H
#define COMPONENTPREVIEWWIDGET_H

#include <QWidget>
#include <QVector>
#include <QVector3D>
#include <QImage>
#include <QTimer>
#include <QElapsedTimer>
#include "modeltypes.h"

class ComponentPreviewWidget : public QWidget
{
    Q_OBJECT

public:
    explicit ComponentPreviewWidget(QWidget *parent = nullptr);
    ~ComponentPreviewWidget() override;

    void setComponentMeshes(const QVector<ExtractedSubMesh> &meshes);
    void clearPreview();
    void setRotationActive(bool active);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct PreviewSubMesh {
        QVector<float> verts;      // centered x, y, z floats
        QVector<quint32> indices;  // triangle index triples
        int numVerts = 0;
        float diffR = 0.72f, diffG = 0.74f, diffB = 0.77f;
        float ambR  = 0.17f, ambG  = 0.19f, ambB  = 0.22f;
        float specR = 0.93f, specG = 0.95f, specB = 0.97f;
        float specLut[256] = {};
    };

    QImage renderFrameAtAngle(float angleDeg, int w, int h) const;

    QVector<PreviewSubMesh> m_meshes;
    QVector<QImage> m_cachedFrames;
    bool m_useFrameCache = false;
    static constexpr int CACHE_SLOTS = 90; // 4-degree steps around 360 deg

    // Reusable per-frame transform scratch buffers
    mutable QVector<float> m_sx, m_sy, m_sz, m_qx, m_qy, m_qz;
    mutable QVector<float> m_zbuf;

    QVector3D m_center;
    QVector3D m_extent = QVector3D(10.0f, 10.0f, 10.0f);
    float m_radius = 10.0f;
    float m_angle = 25.0f;
    QTimer *m_rotateTimer = nullptr;
    QElapsedTimer m_frameTimer;
};

#endif // COMPONENTPREVIEWWIDGET_H
