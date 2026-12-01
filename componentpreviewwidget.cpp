#include "componentpreviewwidget.h"

#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>

ComponentPreviewWidget::ComponentPreviewWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(265);
    setFixedHeight(275);

    m_rotateTimer = new QTimer(this);
    m_rotateTimer->setSingleShot(true);
    m_rotateTimer->setInterval(33); // Self-throttling: never floods GUI event loop
    connect(m_rotateTimer, &QTimer::timeout, this, [this]() {
        qint64 elapsedMs = m_frameTimer.isValid() ? m_frameTimer.restart() : 33;
        if (elapsedMs > 200)
            elapsedMs = 33;
        m_angle += 60.0f * (static_cast<float>(elapsedMs) / 1000.0f);
        if (m_angle >= 360.0f)
            m_angle -= 360.0f;
        update();
    });
}

ComponentPreviewWidget::~ComponentPreviewWidget()
{
    if (m_rotateTimer)
        m_rotateTimer->stop();
}

void ComponentPreviewWidget::setComponentMeshes(const QVector<ExtractedSubMesh> &meshes)
{
    m_meshes.clear();
    m_cachedFrames.clear();
    m_useFrameCache = false;
    m_angle = 25.0f;
    m_frameTimer.restart();

    quint64 totalTris = 0;
    bool first = true;
    float minX = 0.0f, minY = 0.0f, minZ = 0.0f;
    float maxX = 0.0f, maxY = 0.0f, maxZ = 0.0f;

    for (const auto &sub : meshes)
    {
        totalTris += (sub.indexCount / 3);
        const int numVerts = sub.vertexData.size() / static_cast<int>(3 * sizeof(float));
        const float *pts = reinterpret_cast<const float *>(sub.vertexData.constData());
        for (int i = 0; i < numVerts; ++i)
        {
            float x = pts[i * 3 + 0];
            float y = pts[i * 3 + 1];
            float z = pts[i * 3 + 2];
            if (first)
            {
                minX = maxX = x;
                minY = maxY = y;
                minZ = maxZ = z;
                first = false;
            }
            else
            {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
                if (z < minZ) minZ = z;
                if (z > maxZ) maxZ = z;
            }
        }
    }

    if (first || totalTris == 0)
    {
        m_center = QVector3D(0.0f, 0.0f, 0.0f);
        m_extent = QVector3D(10.0f, 10.0f, 10.0f);
        m_radius = 10.0f;
        setRotationActive(false);
        update();
        return;
    }

    m_center = QVector3D((minX + maxX) * 0.5f,
                         (minY + maxY) * 0.5f,
                         (minZ + maxZ) * 0.5f);
    float dx = std::max(1e-4f, maxX - minX);
    float dy = std::max(1e-4f, maxY - minY);
    float dz = std::max(1e-4f, maxZ - minZ);
    m_extent = QVector3D(dx, dy, dz);
    m_radius = std::max(0.005f, 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz));

    // For components > 8k tris, perform watertight vertex-clustering simplification
    // onto a sub-pixel grid so surfaces stay 100% solid while rendering rapidly.
    const bool simplify = (totalTris > 8000);
    const int gridBins = (totalTris > 80000) ? 96 : 128;
    const float invDx = static_cast<float>(gridBins - 1) / dx;
    const float invDy = static_cast<float>(gridBins - 1) / dy;
    const float invDz = static_cast<float>(gridBins - 1) / dz;

    quint64 simplifiedTotalTris = 0;
    m_meshes.reserve(meshes.size());

    for (int s = 0; s < meshes.size(); ++s)
    {
        const auto &sub = meshes[s];
        if (sub.indexCount < 3 || sub.vertexData.isEmpty() || sub.indexData.isEmpty())
            continue;

        PreviewSubMesh pm;
        const int srcVertCount = sub.vertexData.size() / static_cast<int>(3 * sizeof(float));
        const float *srcPts = reinterpret_cast<const float *>(sub.vertexData.constData());
        const quint32 *srcIdx = reinterpret_cast<const quint32 *>(sub.indexData.constData());
        const quint32 srcTriCount = sub.indexCount / 3;

        if (!simplify)
        {
            pm.numVerts = srcVertCount;
            pm.verts.resize(srcVertCount * 3);
            for (int i = 0; i < srcVertCount; ++i)
            {
                pm.verts[i * 3 + 0] = srcPts[i * 3 + 0] - m_center.x();
                pm.verts[i * 3 + 1] = srcPts[i * 3 + 1] - m_center.y();
                pm.verts[i * 3 + 2] = srcPts[i * 3 + 2] - m_center.z();
            }
            pm.indices.resize(static_cast<int>(sub.indexCount));
            std::copy(srcIdx, srcIdx + sub.indexCount, pm.indices.begin());
        }
        else
        {
            struct CellAccum {
                float sx = 0.0f, sy = 0.0f, sz = 0.0f;
                int count = 0;
            };

            QHash<quint32, quint32> cellToNewIdx;
            cellToNewIdx.reserve(srcVertCount / 3 + 16);
            QVector<CellAccum> accum;
            accum.reserve(srcVertCount / 3 + 16);
            QVector<quint32> vertRemap(srcVertCount, 0);

            for (int v = 0; v < srcVertCount; ++v)
            {
                const float vx = srcPts[v * 3 + 0];
                const float vy = srcPts[v * 3 + 1];
                const float vz = srcPts[v * 3 + 2];

                const quint32 gx = static_cast<quint32>(std::min(gridBins - 1, std::max(0, static_cast<int>((vx - minX) * invDx))));
                const quint32 gy = static_cast<quint32>(std::min(gridBins - 1, std::max(0, static_cast<int>((vy - minY) * invDy))));
                const quint32 gz = static_cast<quint32>(std::min(gridBins - 1, std::max(0, static_cast<int>((vz - minZ) * invDz))));
                const quint32 key = (gx << 16) | (gy << 8) | gz;

                auto it = cellToNewIdx.constFind(key);
                quint32 newIdx = 0;
                if (it == cellToNewIdx.constEnd())
                {
                    newIdx = static_cast<quint32>(accum.size());
                    cellToNewIdx.insert(key, newIdx);
                    accum.append({vx - m_center.x(), vy - m_center.y(), vz - m_center.z(), 1});
                }
                else
                {
                    newIdx = it.value();
                    CellAccum &ca = accum[static_cast<int>(newIdx)];
                    ca.sx += (vx - m_center.x());
                    ca.sy += (vy - m_center.y());
                    ca.sz += (vz - m_center.z());
                    ca.count++;
                }
                vertRemap[v] = newIdx;
            }

            pm.numVerts = accum.size();
            pm.verts.resize(pm.numVerts * 3);
            for (int i = 0; i < pm.numVerts; ++i)
            {
                const float invC = 1.0f / static_cast<float>(accum[i].count);
                pm.verts[i * 3 + 0] = accum[i].sx * invC;
                pm.verts[i * 3 + 1] = accum[i].sy * invC;
                pm.verts[i * 3 + 2] = accum[i].sz * invC;
            }

            QSet<quint64> seenTris;
            seenTris.reserve(static_cast<int>(srcTriCount / 4) + 16);
            pm.indices.reserve(static_cast<int>(srcTriCount));

            for (quint32 t = 0; t < srcTriCount; ++t)
            {
                const quint32 raw0 = srcIdx[t * 3 + 0];
                const quint32 raw1 = srcIdx[t * 3 + 1];
                const quint32 raw2 = srcIdx[t * 3 + 2];
                if (raw0 >= static_cast<quint32>(srcVertCount) ||
                    raw1 >= static_cast<quint32>(srcVertCount) ||
                    raw2 >= static_cast<quint32>(srcVertCount))
                    continue;

                const quint32 c0 = vertRemap[static_cast<int>(raw0)];
                const quint32 c1 = vertRemap[static_cast<int>(raw1)];
                const quint32 c2 = vertRemap[static_cast<int>(raw2)];
                if (c0 == c1 || c1 == c2 || c2 == c0)
                    continue;

                // Canonical cyclic order preserves winding while deduplicating identical cell triangles
                quint32 a = c0, b = c1, c = c2;
                if (b < a && b < c) { a = c1; b = c2; c = c0; }
                else if (c < a && c < b) { a = c2; b = c0; c = c1; }

                const quint64 triKey = (static_cast<quint64>(a) << 42) |
                                       (static_cast<quint64>(b) << 21) |
                                       static_cast<quint64>(c);
                if (!seenTris.contains(triKey))
                {
                    seenTris.insert(triKey);
                    pm.indices.append(c0);
                    pm.indices.append(c1);
                    pm.indices.append(c2);
                }
            }
        }

        if (pm.indices.size() < 3)
            continue;

        simplifiedTotalTris += static_cast<quint64>(pm.indices.size() / 3);

        MaterialAppearance mat = getComponentMaterial(s, QColor(sub.colorRgb), sub.hasCustomColor);
        pm.diffR = static_cast<float>(mat.diffuse.redF());
        pm.diffG = static_cast<float>(mat.diffuse.greenF());
        pm.diffB = static_cast<float>(mat.diffuse.blueF());
        pm.ambR  = static_cast<float>(mat.ambient.redF());
        pm.ambG  = static_cast<float>(mat.ambient.greenF());
        pm.ambB  = static_cast<float>(mat.ambient.blueF());
        pm.specR = static_cast<float>(mat.specular.redF());
        pm.specG = static_cast<float>(mat.specular.greenF());
        pm.specB = static_cast<float>(mat.specular.blueF());

        for (int k = 0; k < 256; ++k)
        {
            float nh = static_cast<float>(k) / 255.0f;
            pm.specLut[k] = std::pow(nh, mat.shininess) * 0.72f;
        }

        m_meshes.append(pm);
    }

    if (simplifiedTotalTris > 5000)
    {
        m_useFrameCache = true;
        m_cachedFrames.resize(CACHE_SLOTS);
    }

    setRotationActive(isVisible() && !m_meshes.isEmpty());
    update();
}

void ComponentPreviewWidget::clearPreview()
{
    m_meshes.clear();
    m_cachedFrames.clear();
    m_useFrameCache = false;
    setRotationActive(false);
    update();
}

void ComponentPreviewWidget::setRotationActive(bool active)
{
    if (!m_rotateTimer)
        return;

    if (active && !m_meshes.isEmpty())
    {
        m_frameTimer.restart();
        if (!m_rotateTimer->isActive())
            m_rotateTimer->start();
    }
    else
    {
        if (m_rotateTimer->isActive())
            m_rotateTimer->stop();
    }
}

void ComponentPreviewWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_useFrameCache && !m_cachedFrames.isEmpty())
    {
        for (QImage &img : m_cachedFrames)
        {
            if (!img.isNull() && img.size() != event->size())
            {
                img = QImage();
            }
        }
    }
}

void ComponentPreviewWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    setRotationActive(!m_meshes.isEmpty());
}

void ComponentPreviewWidget::hideEvent(QHideEvent *event)
{
    setRotationActive(false);
    QWidget::hideEvent(event);
}

QImage ComponentPreviewWidget::renderFrameAtAngle(float angleDeg, int W, int H) const
{
    QImage img(W, H, QImage::Format_RGB32);
    img.fill(qRgb(86, 94, 108));

    m_zbuf.resize(W * H);
    std::fill(m_zbuf.begin(), m_zbuf.end(), -1e30f);

    QRgb *imgBase = reinterpret_cast<QRgb *>(img.bits());
    const int imgStride = img.bytesPerLine() / static_cast<int>(sizeof(QRgb));
    float *zData = m_zbuf.data();

    const float degToRad = 3.14159265f / 180.0f;
    const float yaw = angleDeg * degToRad;
    const float cosY = std::cos(yaw);
    const float sinY = std::sin(yaw);

    const float pitch = 24.0f * degToRad;
    const float cosP = std::cos(pitch);
    const float sinP = std::sin(pitch);

    const float wf = static_cast<float>(W);
    const float hf = static_cast<float>(H);
    const float halfXY = std::max(0.002f, 0.5f * std::hypot(m_extent.x(), m_extent.y()));
    const float halfScreenH = std::max(0.002f, halfXY * sinP + 0.5f * m_extent.z() * cosP);
    const float scale = std::min((wf * 0.45f) / halfXY, (hf * 0.45f) / halfScreenH);
    const float cx = wf * 0.5f;
    const float cy = hf * 0.5f;
    const float camDist = m_radius * 5.0f;

    const float l1Len = std::sqrt(0.45f * 0.45f + 0.65f * 0.65f + 0.61f * 0.61f);
    const float l1x = 0.45f / l1Len, l1y = 0.65f / l1Len, l1z = 0.61f / l1Len;
    const float l2Len = std::sqrt(0.65f * 0.65f + 0.35f * 0.35f + 0.67f * 0.67f);
    const float l2x = -0.65f / l2Len, l2y = 0.35f / l2Len, l2z = 0.67f / l2Len;
    const float h1Len = std::sqrt(l1x * l1x + l1y * l1y + (l1z + 1.0f) * (l1z + 1.0f));
    const float h1x = l1x / h1Len, h1y = l1y / h1Len, h1z = (l1z + 1.0f) / h1Len;

    for (const auto &pm : m_meshes)
    {
        const int nVerts = pm.numVerts;
        if (nVerts <= 0 || pm.indices.size() < 3)
            continue;

        m_sx.resize(nVerts);
        m_sy.resize(nVerts);
        m_sz.resize(nVerts);
        m_qx.resize(nVerts);
        m_qy.resize(nVerts);
        m_qz.resize(nVerts);

        float *sxPtr = m_sx.data();
        float *syPtr = m_sy.data();
        float *szPtr = m_sz.data();
        float *qxPtr = m_qx.data();
        float *qyPtr = m_qy.data();
        float *qzPtr = m_qz.data();

        const float *vptr = pm.verts.constData();
        for (int v = 0; v < nVerts; ++v)
        {
            const float vx = vptr[v * 3 + 0];
            const float vy = vptr[v * 3 + 1];
            const float vz = vptr[v * 3 + 2];

            const float x1 = vx * cosY - vy * sinY;
            const float y1 = vx * sinY + vy * cosY;

            const float camY = vz * cosP - y1 * sinP;
            const float camZ = -y1 * cosP - vz * sinP;
            const float f = camDist / std::max(0.01f, camDist - camZ);

            qxPtr[v] = x1;
            qyPtr[v] = camY;
            qzPtr[v] = camZ;
            sxPtr[v] = cx + x1 * scale * f;
            syPtr[v] = cy - camY * scale * f;
            szPtr[v] = camZ;
        }

        const quint32 *idx = pm.indices.constData();
        const int triCount = pm.indices.size() / 3;

        for (int t = 0; t < triCount; ++t)
        {
            const quint32 i0 = idx[t * 3 + 0];
            const quint32 i1 = idx[t * 3 + 1];
            const quint32 i2 = idx[t * 3 + 2];
            if (i0 >= static_cast<quint32>(nVerts) ||
                i1 >= static_cast<quint32>(nVerts) ||
                i2 >= static_cast<quint32>(nVerts))
                continue;

            const float sx0 = sxPtr[i0], sy0 = syPtr[i0];
            const float sx1 = sxPtr[i1], sy1 = syPtr[i1];
            const float sx2 = sxPtr[i2], sy2 = syPtr[i2];

            const float fMinX = std::min(sx0, std::min(sx1, sx2));
            const float fMaxX = std::max(sx0, std::max(sx1, sx2));
            const float fMinY = std::min(sy0, std::min(sy1, sy2));
            const float fMaxY = std::max(sy0, std::max(sy1, sy2));

            const int minX = std::max(0, static_cast<int>(std::ceil(fMinX - 0.5f)));
            const int maxX = std::min(W - 1, static_cast<int>(std::floor(fMaxX - 0.5f)));
            const int minY = std::max(0, static_cast<int>(std::ceil(fMinY - 0.5f)));
            const int maxY = std::min(H - 1, static_cast<int>(std::floor(fMaxY - 0.5f)));
            if (minX > maxX || minY > maxY)
                continue;

            const float area = (sx1 - sx0) * (sy2 - sy0) - (sx2 - sx0) * (sy1 - sy0);
            if (std::fabs(area) < 1e-4f)
                continue;
            const float invArea = 1.0f / area;

            const float e1x = qxPtr[i1] - qxPtr[i0], e1y = qyPtr[i1] - qyPtr[i0], e1z = qzPtr[i1] - qzPtr[i0];
            const float e2x = qxPtr[i2] - qxPtr[i0], e2y = qyPtr[i2] - qyPtr[i0], e2z = qzPtr[i2] - qzPtr[i0];
            float nx = e1y * e2z - e1z * e2y;
            float ny = e1z * e2x - e1x * e2z;
            float nz = e1x * e2y - e1y * e2x;
            const float nLenSq = nx * nx + ny * ny + nz * nz;
            if (nLenSq < 1e-20f)
                continue;
            const float invNLen = 1.0f / std::sqrt(nLenSq);
            nx *= invNLen;
            ny *= invNLen;
            nz *= invNLen;
            if (nz < 0.0f)
            {
                nx = -nx;
                ny = -ny;
                nz = -nz;
            }

            const float d1 = std::max(0.0f, nx * l1x + ny * l1y + nz * l1z);
            const float d2 = std::max(0.0f, nx * l2x + ny * l2y + nz * l2z);
            const float nh = std::max(0.0f, nx * h1x + ny * h1y + nz * h1z);
            const int lutIdx = std::min(255, std::max(0, static_cast<int>(nh * 255.0f)));
            const float spec1 = pm.specLut[lutIdx];
            const float diffGain = d1 * 1.05f + d2 * 0.35f;

            const int cr = std::min(255, std::max(0, static_cast<int>((pm.ambR + pm.diffR * diffGain + pm.specR * spec1) * 255.0f)));
            const int cg = std::min(255, std::max(0, static_cast<int>((pm.ambG + pm.diffG * diffGain + pm.specG * spec1) * 255.0f)));
            const int cb = std::min(255, std::max(0, static_cast<int>((pm.ambB + pm.diffB * diffGain + pm.specB * spec1) * 255.0f)));
            const QRgb triRgb = qRgb(cr, cg, cb);

            const float sz0 = szPtr[i0], sz1 = szPtr[i1], sz2 = szPtr[i2];

            const float dw0_dx = (sy1 - sy2) * invArea;
            const float dw0_dy = (sx2 - sx1) * invArea;
            const float dw1_dx = (sy2 - sy0) * invArea;
            const float dw1_dy = (sx0 - sx2) * invArea;

            const float startX = static_cast<float>(minX) + 0.5f;
            const float startY = static_cast<float>(minY) + 0.5f;
            float w0Row = ((sx1 - startX) * (sy2 - startY) - (sx2 - startX) * (sy1 - startY)) * invArea;
            float w1Row = ((sx2 - startX) * (sy0 - startY) - (sx0 - startX) * (sy2 - startY)) * invArea;

            for (int py = minY; py <= maxY; ++py)
            {
                QRgb *rowRgb = imgBase + py * imgStride;
                float *rowZ = zData + py * W;
                float w0 = w0Row;
                float w1 = w1Row;

                for (int px = minX; px <= maxX; ++px)
                {
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 >= -1e-4f && w1 >= -1e-4f && w2 >= -1e-4f)
                    {
                        const float z = w0 * sz0 + w1 * sz1 + w2 * sz2;
                        if (z > rowZ[px])
                        {
                            rowZ[px] = z;
                            rowRgb[px] = triRgb;
                        }
                    }
                    w0 += dw0_dx;
                    w1 += dw1_dx;
                }
                w0Row += dw0_dy;
                w1Row += dw1_dy;
            }
        }
    }

    return img;
}

void ComponentPreviewWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    const int W = width();
    const int H = height();
    if (W <= 4 || H <= 4)
        return;

    QPainter painter(this);
    if (m_meshes.isEmpty())
    {
        painter.fillRect(rect(), QColor(86, 94, 108));
        return;
    }

    if (m_useFrameCache && m_cachedFrames.size() == CACHE_SLOTS)
    {
        int slot = static_cast<int>(std::round(m_angle / (360.0f / CACHE_SLOTS))) % CACHE_SLOTS;
        if (slot < 0)
            slot += CACHE_SLOTS;
        if (m_cachedFrames[slot].isNull() || m_cachedFrames[slot].size() != QSize(W, H))
        {
            float snappedAngle = slot * (360.0f / CACHE_SLOTS);
            m_cachedFrames[slot] = renderFrameAtAngle(snappedAngle, W, H);
        }
        painter.drawImage(0, 0, m_cachedFrames[slot]);
    }
    else
    {
        QImage frame = renderFrameAtAngle(m_angle, W, H);
        painter.drawImage(0, 0, frame);
    }

    if (m_rotateTimer && isVisible() && !m_meshes.isEmpty())
    {
        m_rotateTimer->start();
    }
}
