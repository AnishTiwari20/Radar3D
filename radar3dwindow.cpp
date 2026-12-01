#include "radar3dwindow.h"

#include <Qt3DRender/QCamera>
#include <Qt3DRender/QCameraLens>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QVector3D>
#include <QVector4D>
#include <QMatrix4x4>
#include <QQuaternion>
#include <QDebug>
#include <Qt3DExtras/QPhongMaterial>
#include <Qt3DCore/QEntity>
#include <Qt3DRender/QObjectPicker>
#include <algorithm>
#include <cmath>

Radar3DWindow::Radar3DWindow(QScreen *screen)
    : Qt3DExtras::Qt3DWindow(screen)
{
}

void Radar3DWindow::registerComponent(Qt3DCore::QEntity *entity,
                                      const QString &name,
                                      const QColor &color,
                                      const QVector<PickSubMesh> &pickMeshes)
{
    if (!entity)
        return;

    m_componentNames.insert(entity, name);
    m_nameToEntity.insert(name, entity);
    m_originalColors.insert(entity, color);

    for (Qt3DExtras::QPhongMaterial *mat : getEntityMaterials(entity))
    {
        if (!m_originalMaterialProps.contains(mat))
        {
            OriginalMaterialState st;
            st.diffuse = mat->diffuse();
            st.ambient = mat->ambient();
            st.specular = mat->specular();
            st.shininess = mat->shininess();
            m_originalMaterialProps.insert(mat, st);
        }
    }

    if (!pickMeshes.isEmpty())
    {
        PickableComponent pickComp;
        pickComp.entity = entity;
        pickComp.subMeshes = pickMeshes;

        bool first = true;
        float minX = 0.0f, minY = 0.0f, minZ = 0.0f;
        float maxX = 0.0f, maxY = 0.0f, maxZ = 0.0f;
        for (const auto &sub : pickMeshes)
        {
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
        if (!first)
        {
            const float pad = 1e-4f;
            pickComp.bndMin = QVector3D(minX - pad, minY - pad, minZ - pad);
            pickComp.bndMax = QVector3D(maxX + pad, maxY + pad, maxZ + pad);
            pickComp.hasBounds = true;
            m_pickableComponents.append(pickComp);
        }
    }
}

void Radar3DWindow::clearRegisteredComponents()
{
    m_selectedEntity = nullptr;
    m_pickableComponents.clear();
    m_componentNames.clear();
    m_nameToEntity.clear();
    m_originalColors.clear();
    m_originalMaterialProps.clear();
}

QList<Qt3DExtras::QPhongMaterial *> Radar3DWindow::getEntityMaterials(Qt3DCore::QEntity *entity)
{
    QList<Qt3DExtras::QPhongMaterial *> list;
    if (!entity)
        return list;

    auto addMaterialsFromEntity = [&list](Qt3DCore::QEntity *ent) {
        if (!ent)
            return;
        for (Qt3DCore::QComponent *comp : ent->components())
        {
            if (auto mat = qobject_cast<Qt3DExtras::QPhongMaterial *>(comp))
            {
                if (!list.contains(mat))
                    list.append(mat);
            }
        }
    };

    addMaterialsFromEntity(entity);
    for (Qt3DCore::QEntity *child : entity->findChildren<Qt3DCore::QEntity *>())
    {
        addMaterialsFromEntity(child);
    }
    return list;
}

void Radar3DWindow::wheelEvent(QWheelEvent *event)
{
    Qt3DRender::QCamera *cam = camera();
    if (!cam)
    {
        event->ignore();
        return;
    }

    const int delta = event->angleDelta().y();
    if (delta == 0)
    {
        event->ignore();
        return;
    }

    // Smooth, gradual zoom: 10% per tick
    float factor = (delta > 0) ? 0.90f : 1.11f;

    QVector3D direction = cam->position() - cam->viewCenter();
    cam->setPosition(cam->viewCenter() + direction * factor);
    event->accept();
}

void Radar3DWindow::mousePressEvent(QMouseEvent *event)
{
    m_pressPos = event->pos();
    m_lastMousePos = event->pos();
    m_hasDragged = false;

    // Pan: Middle Button, Right Button, or Shift + Left Button
    if (event->button() == Qt::MiddleButton ||
        event->button() == Qt::RightButton ||
        (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ShiftModifier)))
    {
        m_isPanning = true;
        m_isRotating = false;
    }
    // Rotate / Orbit: Left Button
    else if (event->button() == Qt::LeftButton)
    {
        m_isRotating = true;
        m_isPanning = false;
    }

    Qt3DExtras::Qt3DWindow::mousePressEvent(event);
}

void Radar3DWindow::mouseMoveEvent(QMouseEvent *event)
{
    QPoint delta = event->pos() - m_lastMousePos;

    if ((event->pos() - m_pressPos).manhattanLength() > 8)
    {
        m_hasDragged = true;
    }
    else if (m_isPanning || m_isRotating)
    {
        m_lastMousePos = event->pos();
    }

    if (m_isPanning && m_hasDragged && camera())
    {
        panCamera(delta.x(), delta.y());
        m_lastMousePos = event->pos();
        event->accept();
        return;
    }
    else if (m_isRotating && m_hasDragged && camera())
    {
        rotateCamera(delta.x(), delta.y());
        m_lastMousePos = event->pos();
        event->accept();
        return;
    }

    Qt3DExtras::Qt3DWindow::mouseMoveEvent(event);
}

void Radar3DWindow::mouseReleaseEvent(QMouseEvent *event)
{
    const bool wasLeftClick = (event->button() == Qt::LeftButton && !m_hasDragged);
    m_isRotating = false;
    m_isPanning = false;
    Qt3DExtras::Qt3DWindow::mouseReleaseEvent(event);

    if (wasLeftClick)
    {
        QVector3D hitPoint;
        Qt3DCore::QEntity *hitEntity = pickComponentAt(event->pos(), hitPoint);
        if (hitEntity && m_componentNames.contains(hitEntity))
        {
            if (m_selectedEntity == hitEntity)
            {
                clearSelection();
            }
            else
            {
                selectComponent(hitEntity);
                QString name = m_componentNames.value(hitEntity, hitEntity->objectName());
                emit componentSelected(name, hitPoint);
            }
        }
    }
}

Qt3DCore::QEntity *Radar3DWindow::pickComponentAt(const QPoint &pos, QVector3D &outWorldPoint) const
{
    Qt3DRender::QCamera *cam = camera();
    if (!cam || width() <= 0 || height() <= 0 || m_pickableComponents.isEmpty())
        return nullptr;

    const double ndcX = (2.0 * static_cast<double>(pos.x())) / static_cast<double>(width()) - 1.0;
    const double ndcY = 1.0 - (2.0 * static_cast<double>(pos.y())) / static_cast<double>(height());

    QVector3D rayOrigin;
    QVector3D rayDir;

    if (cam->projectionType() == Qt3DRender::QCameraLens::PerspectiveProjection)
    {
        QVector3D camPos = cam->position();
        QVector3D forward = cam->viewCenter() - camPos;
        if (forward.lengthSquared() < 1e-10f)
            return nullptr;
        forward.normalize();

        QVector3D upHint = cam->upVector();
        if (upHint.lengthSquared() < 1e-10f)
            upHint = QVector3D(0.0f, 0.0f, 1.0f);
        upHint.normalize();

        QVector3D right = QVector3D::crossProduct(forward, upHint);
        if (right.lengthSquared() < 1e-8f)
        {
            QVector3D alt = (std::fabs(forward.z()) < 0.9f) ? QVector3D(0.0f, 0.0f, 1.0f) : QVector3D(0.0f, 1.0f, 0.0f);
            right = QVector3D::crossProduct(forward, alt);
        }
        right.normalize();
        QVector3D up = QVector3D::crossProduct(right, forward).normalized();

        const double degToRad = 3.14159265358979323846 / 180.0;
        const double halfH = std::tan(static_cast<double>(cam->fieldOfView()) * 0.5 * degToRad);
        const double aspect = static_cast<double>(width()) / static_cast<double>(qMax(1, height()));
        const double halfW = halfH * aspect;

        const double dxD = static_cast<double>(forward.x()) +
                           static_cast<double>(right.x()) * (ndcX * halfW) +
                           static_cast<double>(up.x()) * (ndcY * halfH);
        const double dyD = static_cast<double>(forward.y()) +
                           static_cast<double>(right.y()) * (ndcX * halfW) +
                           static_cast<double>(up.y()) * (ndcY * halfH);
        const double dzD = static_cast<double>(forward.z()) +
                           static_cast<double>(right.z()) * (ndcX * halfW) +
                           static_cast<double>(up.z()) * (ndcY * halfH);
        const double len = std::sqrt(dxD * dxD + dyD * dyD + dzD * dzD);
        if (len < 1e-12)
            return nullptr;

        rayOrigin = camPos;
        rayDir = QVector3D(static_cast<float>(dxD / len),
                           static_cast<float>(dyD / len),
                           static_cast<float>(dzD / len));
    }
    else
    {
        QMatrix4x4 proj = cam->lens()->projectionMatrix();
        QMatrix4x4 view;
        view.lookAt(cam->position(), cam->viewCenter(), cam->upVector());
        bool invertible = false;
        QMatrix4x4 invVP = (proj * view).inverted(&invertible);
        if (!invertible)
            return nullptr;

        QVector4D nearPt = invVP * QVector4D(static_cast<float>(ndcX), static_cast<float>(ndcY), -1.0f, 1.0f);
        QVector4D midPt  = invVP * QVector4D(static_cast<float>(ndcX), static_cast<float>(ndcY),  0.0f, 1.0f);
        if (std::fabs(nearPt.w()) < 1e-9f || std::fabs(midPt.w()) < 1e-9f)
            return nullptr;

        rayOrigin = (nearPt / nearPt.w()).toVector3D();
        QVector3D rayMid = (midPt / midPt.w()).toVector3D();
        QVector3D vec = rayMid - rayOrigin;
        if (vec.lengthSquared() < 1e-12f)
            return nullptr;
        rayDir = vec.normalized();
    }

    auto intersectAABB = [](const QVector3D &orig, const QVector3D &dir,
                            const QVector3D &bmin, const QVector3D &bmax, double &tNearOut) -> bool {
        double tmin = 0.0;
        double tmax = 1e30;
        for (int axis = 0; axis < 3; ++axis)
        {
            double o = orig[axis];
            double d = dir[axis];
            double lo = bmin[axis];
            double hi = bmax[axis];
            if (std::fabs(d) < 1e-12)
            {
                if (o < lo || o > hi)
                    return false;
            }
            else
            {
                double invD = 1.0 / d;
                double t1 = (lo - o) * invD;
                double t2 = (hi - o) * invD;
                if (t1 > t2)
                    std::swap(t1, t2);
                tmin = std::max(tmin, t1);
                tmax = std::min(tmax, t2);
                if (tmin > tmax)
                    return false;
            }
        }
        tNearOut = tmin;
        return true;
    };

    struct Candidate {
        int index;
        double tNear;
    };
    QVector<Candidate> candidates;
    candidates.reserve(16);

    for (int i = 0; i < m_pickableComponents.size(); ++i)
    {
        const auto &comp = m_pickableComponents[i];
        if (!comp.hasBounds || !comp.entity)
            continue;
        double tNear = 0.0;
        if (intersectAABB(rayOrigin, rayDir, comp.bndMin, comp.bndMax, tNear))
        {
            candidates.append({i, tNear});
        }
    }

    if (candidates.isEmpty())
        return nullptr;

    std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) {
        return a.tNear < b.tNear;
    });

    const double ox = rayOrigin.x(), oy = rayOrigin.y(), oz = rayOrigin.z();
    const double dx = rayDir.x(),    dy = rayDir.y(),    dz = rayDir.z();

    double bestT = 1e30;
    Qt3DCore::QEntity *bestEntity = nullptr;

    for (const auto &cand : candidates)
    {
        if (cand.tNear >= bestT)
            break;

        const auto &comp = m_pickableComponents[cand.index];
        for (const auto &sub : comp.subMeshes)
        {
            if (sub.indexCount < 3 || sub.vertexData.isEmpty() || sub.indexData.isEmpty())
                continue;

            const int numVerts = sub.vertexData.size() / static_cast<int>(3 * sizeof(float));
            const float *pts = reinterpret_cast<const float *>(sub.vertexData.constData());
            const quint32 *indices = reinterpret_cast<const quint32 *>(sub.indexData.constData());
            const quint32 triCount = sub.indexCount / 3;

            for (quint32 tIdx = 0; tIdx < triCount; ++tIdx)
            {
                const quint32 i0 = indices[tIdx * 3 + 0];
                const quint32 i1 = indices[tIdx * 3 + 1];
                const quint32 i2 = indices[tIdx * 3 + 2];
                if (i0 >= static_cast<quint32>(numVerts) ||
                    i1 >= static_cast<quint32>(numVerts) ||
                    i2 >= static_cast<quint32>(numVerts))
                    continue;

                const double v0x = pts[i0 * 3 + 0], v0y = pts[i0 * 3 + 1], v0z = pts[i0 * 3 + 2];
                const double e1x = pts[i1 * 3 + 0] - v0x;
                const double e1y = pts[i1 * 3 + 1] - v0y;
                const double e1z = pts[i1 * 3 + 2] - v0z;
                const double e2x = pts[i2 * 3 + 0] - v0x;
                const double e2y = pts[i2 * 3 + 1] - v0y;
                const double e2z = pts[i2 * 3 + 2] - v0z;

                // pvec = rayDir x e2
                const double px = dy * e2z - dz * e2y;
                const double py = dz * e2x - dx * e2z;
                const double pz = dx * e2y - dy * e2x;

                const double det = e1x * px + e1y * py + e1z * pz;
                if (std::fabs(det) < 1e-12)
                    continue;

                const double invDet = 1.0 / det;
                const double tx = ox - v0x;
                const double ty = oy - v0y;
                const double tz = oz - v0z;

                const double u = (tx * px + ty * py + tz * pz) * invDet;
                if (u < -1e-6 || u > 1.0 + 1e-6)
                    continue;

                // qvec = tvec x e1
                const double qx = ty * e1z - tz * e1y;
                const double qy = tz * e1x - tx * e1z;
                const double qz = tx * e1y - ty * e1x;

                const double v = (dx * qx + dy * qy + dz * qz) * invDet;
                if (v < -1e-6 || (u + v) > 1.0 + 1e-6)
                    continue;

                const double t = (e2x * qx + e2y * qy + e2z * qz) * invDet;
                if (t > 0.0 && t < bestT)
                {
                    bestT = t;
                    bestEntity = comp.entity;
                }
            }
        }
    }

    if (bestEntity)
    {
        outWorldPoint = rayOrigin + rayDir * static_cast<float>(bestT);
    }
    return bestEntity;
}

void Radar3DWindow::rotateCamera(float dx, float dy)
{
    Qt3DRender::QCamera *cam = camera();
    if (!cam)
        return;

    const float sensitivity = 0.40f;
    float yawAngle = -dx * sensitivity;
    float pitchAngle = -dy * sensitivity;

    QVector3D viewCenter = cam->viewCenter();
    QVector3D position = cam->position();
    QVector3D dir = position - viewCenter;
    float distance = dir.length();
    if (distance < 1e-4f)
        return;

    QVector3D worldUp(0.0f, 0.0f, 1.0f);

    // 1. Yaw around fixed World Z axis (turntable orbit)
    QQuaternion qYaw = QQuaternion::fromAxisAndAngle(worldUp, yawAngle);
    dir = qYaw.rotatedVector(dir);

    // 2. Right vector perpendicular to current dir and worldUp
    QVector3D right = QVector3D::crossProduct(dir, worldUp).normalized();
    if (right.lengthSquared() < 0.01f)
    {
        right = QVector3D::crossProduct(dir, cam->upVector()).normalized();
    }

    // 3. Pitch around local right axis with pole clamping to prevent flipping upside down
    QQuaternion qPitch = QQuaternion::fromAxisAndAngle(right, pitchAngle);
    QVector3D testDir = qPitch.rotatedVector(dir);

    float dotZ = QVector3D::dotProduct(testDir.normalized(), worldUp);
    if (qAbs(dotZ) < 0.98f)
    {
        dir = testDir;
    }

    cam->setPosition(viewCenter + dir);
    cam->setUpVector(worldUp);
}

void Radar3DWindow::panCamera(float dx, float dy)
{
    Qt3DRender::QCamera *cam = camera();
    if (!cam)
        return;

    float distance = (cam->position() - cam->viewCenter()).length();
    float panSpeed = distance * 0.0012f;

    QVector3D forward = (cam->viewCenter() - cam->position()).normalized();
    QVector3D up = cam->upVector().normalized();
    QVector3D right = QVector3D::crossProduct(forward, up).normalized();
    QVector3D actualUp = QVector3D::crossProduct(right, forward).normalized();

    QVector3D panOffset = (-right * dx + actualUp * dy) * panSpeed;

    cam->setPosition(cam->position() + panOffset);
    cam->setViewCenter(cam->viewCenter() + panOffset);
}

void Radar3DWindow::onComponentClicked(Qt3DRender::QPickEvent *event)
{
    if (!event)
        return;

    if (event->button() != Qt3DRender::QPickEvent::LeftButton)
        return;

    // If the user was dragging to rotate or pan, ignore component click!
    if (m_hasDragged)
        return;

    Qt3DRender::QObjectPicker *picker = qobject_cast<Qt3DRender::QObjectPicker *>(sender());
    if (!picker)
        return;

    Qt3DCore::QEntity *entity = qobject_cast<Qt3DCore::QEntity *>(picker->parent());
    if (!entity)
        return;

    // If clicked entity is a child mesh entity of a registered component, walk up to parent
    while (entity && !m_componentNames.contains(entity))
    {
        Qt3DCore::QEntity *parentEnt = qobject_cast<Qt3DCore::QEntity *>(entity->parentEntity());
        if (!parentEnt)
            break;
        entity = parentEnt;
    }

    if (!entity || !m_componentNames.contains(entity))
        return;

    // Toggle unselect if already selected
    if (m_selectedEntity == entity)
    {
        clearSelection();
        return;
    }

    selectComponent(entity);

    QString name = m_componentNames.value(entity, entity->objectName());
    emit componentSelected(name, event->worldIntersection());
}

void Radar3DWindow::selectComponent(Qt3DCore::QEntity *entity)
{
    if (!entity)
    {
        clearSelection();
        return;
    }

    // Toggle unselect
    if (m_selectedEntity == entity)
    {
        clearSelection();
        return;
    }

    // 1. Restore previous entity's color and material
    if (m_selectedEntity != nullptr)
    {
        QColor orig = m_originalColors.value(m_selectedEntity, QColor(140, 148, 160));
        for (Qt3DExtras::QPhongMaterial *mat : getEntityMaterials(m_selectedEntity))
        {
            if (m_originalMaterialProps.contains(mat))
            {
                const auto &st = m_originalMaterialProps.value(mat);
                mat->setDiffuse(st.diffuse);
                mat->setAmbient(st.ambient);
                mat->setSpecular(st.specular);
                mat->setShininess(st.shininess);
            }
            else
            {
                mat->setDiffuse(orig);
                mat->setAmbient(orig.darker(140));
                mat->setSpecular(QColor(242, 246, 255));
                mat->setShininess(72.0f);
            }
        }
    }

    // 2. Highlight new entity in Satin Metallic Cobalt-Steel Blue (preserves edges and surface details)
    const QColor selDiffuse(64, 148, 226);
    const QColor selAmbient(26, 62, 102);
    const QColor selSpecular(185, 222, 255);

    for (Qt3DExtras::QPhongMaterial *mat : getEntityMaterials(entity))
    {
        if (!m_originalMaterialProps.contains(mat))
        {
            OriginalMaterialState st;
            st.diffuse = mat->diffuse();
            st.ambient = mat->ambient();
            st.specular = mat->specular();
            st.shininess = mat->shininess();
            m_originalMaterialProps.insert(mat, st);
        }
        mat->setDiffuse(selDiffuse);
        mat->setAmbient(selAmbient);
        mat->setSpecular(selSpecular);
        mat->setShininess(76.0f);
    }

    m_selectedEntity = entity;
    requestUpdate();
}

void Radar3DWindow::selectComponentByName(const QString &name)
{
    Qt3DCore::QEntity *entity = m_nameToEntity.value(name, nullptr);
    if (entity)
    {
        if (m_selectedEntity == entity)
        {
            clearSelection();
            return;
        }
        selectComponent(entity);
        emit componentSelected(name, QVector3D());
    }
}

void Radar3DWindow::clearSelection()
{
    if (m_selectedEntity != nullptr)
    {
        QColor orig = m_originalColors.value(m_selectedEntity, QColor(140, 148, 160));
        for (Qt3DExtras::QPhongMaterial *mat : getEntityMaterials(m_selectedEntity))
        {
            if (m_originalMaterialProps.contains(mat))
            {
                const auto &st = m_originalMaterialProps.value(mat);
                mat->setDiffuse(st.diffuse);
                mat->setAmbient(st.ambient);
                mat->setSpecular(st.specular);
                mat->setShininess(st.shininess);
            }
            else
            {
                mat->setDiffuse(orig);
                mat->setAmbient(orig.darker(140));
                mat->setSpecular(QColor(242, 246, 255));
                mat->setShininess(72.0f);
            }
        }
        m_selectedEntity = nullptr;
        requestUpdate();
    }
    emit selectionCleared();
}
