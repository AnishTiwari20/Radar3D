#include "fbxloader.h"
#include "ufbx.h"

#include <QFileInfo>
#include <QDebug>
#include <QElapsedTimer>
#include <QHash>
#include <algorithm>
#include <cmath>

FbxLoader::FbxLoader()
{
}

FbxLoader::~FbxLoader()
{
}

bool FbxLoader::load(const QString &filePath,
                     ModelLoadResult &result,
                     const std::function<void(int percent, const QString &text)> &progressCb,
                     const std::atomic<bool> *cancelled)
{
    QElapsedTimer timer;
    timer.start();

    result.filePath = filePath;
    result.modelName = QFileInfo(filePath).fileName();
    result.success = false;
    result.components.clear();
    result.totalTriangles = 0;

    if (progressCb)
        progressCb(10, "Opening FBX file...");

    ufbx_load_opts opts = { 0 };
    opts.target_axes = ufbx_axes_right_handed_z_up; // Align coordinate system with CAD right-handed Z-up
    opts.generate_missing_normals = true;          // Ensure every vertex has a normal vector
    opts.allow_empty_faces = false;
    opts.ignore_animation = true;                  // Skip animation curves on large FBX files
    opts.ignore_embedded = true;                   // Skip embedded textures/media to save RAM & time

    ufbx_error error;
    ufbx_scene *scene = ufbx_load_file(filePath.toUtf8().constData(), &opts, &error);
    if (!scene)
    {
        result.errorMessage = QString("Failed to load FBX: %1").arg(error.description.data);
        qWarning() << result.errorMessage;
        return false;
    }

    if (cancelled && cancelled->load())
    {
        ufbx_free_scene(scene);
        return false;
    }

    if (progressCb)
        progressCb(30, "Extracting FBX component hierarchy & geometries...");

    double minX = 1e9, minY = 1e9, minZ = 1e9;
    double maxX = -1e9, maxY = -1e9, maxZ = -1e9;
    bool hasBounds = false;

    const size_t totalNodes = scene->nodes.count;
    int componentIndex = 0;
    QHash<QString, int> nameCounts;

    for (size_t n = 0; n < totalNodes; ++n)
    {
        if (cancelled && cancelled->load())
        {
            ufbx_free_scene(scene);
            return false;
        }

        ufbx_node *node = scene->nodes.data[n];
        if (!node || !node->mesh)
            continue;

        // Skip invisible helper/dummy nodes if explicitly hidden
        if (!node->visible)
            continue;

        ufbx_mesh *mesh = node->mesh;
        if (mesh->num_faces == 0 || mesh->num_triangles == 0)
            continue;

        QString compName;
        if (node->name.length > 0)
            compName = QString::fromUtf8(node->name.data, static_cast<int>(node->name.length)).trimmed();
        if (compName.isEmpty() && mesh->name.length > 0)
            compName = QString::fromUtf8(mesh->name.data, static_cast<int>(mesh->name.length)).trimmed();
        if (compName.isEmpty())
            compName = QString("Component_%1").arg(componentIndex + 1);

        int count = nameCounts.value(compName, 0) + 1;
        nameCounts.insert(compName, count);
        if (count > 1)
        {
            compName = QString("%1 (%2)").arg(compName).arg(count);
        }

        ExtractedComponent comp;
        comp.name = compName;
        comp.hasCustomColor = false;

        ufbx_matrix geomToWorld = node->geometry_to_world;
        ufbx_matrix normMat = ufbx_matrix_for_normals(&geomToWorld);
        const bool flipWinding = (ufbx_matrix_determinant(&geomToWorld) < 0.0);

        // Preallocate triangle indices buffer (max 3 indices per max face triangle)
        size_t maxTriIndices = qMax(static_cast<size_t>(3), mesh->max_face_triangles * 3);
        QVector<uint32_t> triBuffer(static_cast<int>(maxTriIndices));

        // Reusable O(1) generation-stamped index remapping arrays (avoids repeated std::fill across submeshes)
        QVector<int> remapStamp(static_cast<int>(mesh->num_indices), 0);
        QVector<int> remapVal(static_cast<int>(mesh->num_indices), 0);
        int currentStamp = 0;

        // Process each material part (or entire mesh if single part)
        size_t partCount = mesh->material_parts.count;
        if (partCount == 0)
            partCount = 1;

        for (size_t p = 0; p < partCount; ++p)
        {
            currentStamp++;
            const ufbx_mesh_part *part = (mesh->material_parts.count > 0) ? &mesh->material_parts.data[p] : nullptr;
            size_t matIndex = part ? static_cast<size_t>(part->index) : p;

            ufbx_material *mat = nullptr;
            if (matIndex < node->materials.count)
                mat = node->materials.data[matIndex];
            else if (matIndex < mesh->materials.count)
                mat = mesh->materials.data[matIndex];

            QColor partColor;
            bool hasPartColor = false;
            if (mat)
            {
                if (mat->pbr.base_color.has_value)
                {
                    ufbx_vec3 c = mat->pbr.base_color.value_vec3;
                    bool isTextureBlackPlaceholder = (mat->pbr.base_color.texture != nullptr) &&
                                                     ((c.x + c.y + c.z) < 0.15);
                    if (!isTextureBlackPlaceholder)
                    {
                        partColor = QColor::fromRgbF(qBound(0.0, static_cast<double>(c.x), 1.0),
                                                     qBound(0.0, static_cast<double>(c.y), 1.0),
                                                     qBound(0.0, static_cast<double>(c.z), 1.0));
                        hasPartColor = true;
                    }
                }
                if (!hasPartColor && mat->fbx.diffuse_color.has_value)
                {
                    ufbx_vec3 c = mat->fbx.diffuse_color.value_vec3;
                    bool isTextureBlackPlaceholder = (mat->fbx.diffuse_color.texture != nullptr) &&
                                                     ((c.x + c.y + c.z) < 0.15);
                    if (!isTextureBlackPlaceholder)
                    {
                        partColor = QColor::fromRgbF(qBound(0.0, static_cast<double>(c.x), 1.0),
                                                     qBound(0.0, static_cast<double>(c.y), 1.0),
                                                     qBound(0.0, static_cast<double>(c.z), 1.0));
                        hasPartColor = true;
                    }
                }
            }

            if (p == 0)
            {
                comp.primaryColor = partColor;
                comp.hasCustomColor = hasPartColor;
            }

            // Determine faces to process for this part
            size_t numFaces = part ? part->num_faces : mesh->num_faces;
            if (numFaces == 0)
                continue;

            QVector<float> vertexFloats;
            QVector<float> normalFloats;
            QVector<uint32_t> indexUints;
            const size_t estTris = part ? qMax(part->num_triangles, numFaces) : qMax(mesh->num_triangles, numFaces);
            indexUints.reserve(static_cast<int>(estTris * 3));
            vertexFloats.reserve(static_cast<int>(estTris * 3));
            normalFloats.reserve(static_cast<int>(estTris * 3));

            uint32_t currentVertexCount = 0;

            for (size_t f = 0; f < numFaces; ++f)
            {
                if (cancelled && ((f & 4095) == 0) && cancelled->load())
                {
                    ufbx_free_scene(scene);
                    return false;
                }
                size_t faceIndex = part ? part->face_indices.data[f] : f;
                if (faceIndex >= mesh->faces.count)
                    continue;

                ufbx_face face = mesh->faces.data[faceIndex];
                if (face.num_indices < 3)
                    continue;

                uint32_t numTris = ufbx_triangulate_face(triBuffer.data(), triBuffer.size(), mesh, face);

                for (uint32_t tri = 0; tri < numTris; ++tri)
                {
                    uint32_t triIndices[3] = {
                        triBuffer[tri * 3 + 0],
                        triBuffer[tri * 3 + (flipWinding ? 2 : 1)],
                        triBuffer[tri * 3 + (flipWinding ? 1 : 2)]
                    };

                    if (triIndices[0] >= mesh->num_indices ||
                        triIndices[1] >= mesh->num_indices ||
                        triIndices[2] >= mesh->num_indices)
                    {
                        continue;
                    }

                    for (int k = 0; k < 3; ++k)
                    {
                        uint32_t idx = triIndices[k];
                        const int slot = static_cast<int>(idx);
                        int mappedIdx = (remapStamp[slot] == currentStamp) ? remapVal[slot] : -1;
                        if (mappedIdx == -1)
                        {
                            mappedIdx = static_cast<int>(currentVertexCount++);
                            remapStamp[slot] = currentStamp;
                            remapVal[slot] = mappedIdx;

                            // Position
                            uint32_t posIdx = mesh->vertex_position.indices.data[idx];
                            ufbx_vec3 lpos = mesh->vertex_position.values.data[posIdx];
                            ufbx_vec3 wpos = ufbx_transform_position(&geomToWorld, lpos);

                            vertexFloats.append(static_cast<float>(wpos.x));
                            vertexFloats.append(static_cast<float>(wpos.y));
                            vertexFloats.append(static_cast<float>(wpos.z));

                            // Bounding box
                            minX = qMin(minX, static_cast<double>(wpos.x));
                            minY = qMin(minY, static_cast<double>(wpos.y));
                            minZ = qMin(minZ, static_cast<double>(wpos.z));
                            maxX = qMax(maxX, static_cast<double>(wpos.x));
                            maxY = qMax(maxY, static_cast<double>(wpos.y));
                            maxZ = qMax(maxZ, static_cast<double>(wpos.z));
                            hasBounds = true;

                            // Normal
                            if (mesh->vertex_normal.exists)
                            {
                                uint32_t nrmIdx = mesh->vertex_normal.indices.data[idx];
                                ufbx_vec3 lnrm = mesh->vertex_normal.values.data[nrmIdx];
                                ufbx_vec3 wnrm = ufbx_vec3_normalize(ufbx_transform_direction(&normMat, lnrm));
                                double lenSq = wnrm.x * wnrm.x + wnrm.y * wnrm.y + wnrm.z * wnrm.z;
                                if (std::isfinite(lenSq) && lenSq > 1e-10)
                                {
                                    normalFloats.append(static_cast<float>(wnrm.x));
                                    normalFloats.append(static_cast<float>(wnrm.y));
                                    normalFloats.append(static_cast<float>(wnrm.z));
                                }
                                else
                                {
                                    normalFloats.append(0.0f);
                                    normalFloats.append(0.0f);
                                    normalFloats.append(1.0f);
                                }
                            }
                            else
                            {
                                normalFloats.append(0.0f);
                                normalFloats.append(0.0f);
                                normalFloats.append(1.0f);
                            }
                        }

                        indexUints.append(static_cast<uint32_t>(mappedIdx));
                    }
                }
            }

            if (!indexUints.isEmpty())
            {
                ExtractedSubMesh sub;
                sub.colorRgb = static_cast<quint32>(partColor.rgba());
                sub.hasCustomColor = hasPartColor;
                sub.vertexData = QByteArray(reinterpret_cast<const char *>(vertexFloats.constData()),
                                            static_cast<int>(vertexFloats.size() * sizeof(float)));
                sub.normalData = QByteArray(reinterpret_cast<const char *>(normalFloats.constData()),
                                            static_cast<int>(normalFloats.size() * sizeof(float)));
                sub.indexData = QByteArray(reinterpret_cast<const char *>(indexUints.constData()),
                                           static_cast<int>(indexUints.size() * sizeof(uint32_t)));
                sub.indexCount = static_cast<quint32>(indexUints.size());

                result.totalTriangles += static_cast<int>(sub.indexCount / 3);
                comp.subMeshes.append(sub);
            }
        }

        if (!comp.subMeshes.isEmpty())
        {
            result.components.append(comp);
            componentIndex++;
        }

        if (progressCb && totalNodes > 0 && (n % 10 == 0 || n == totalNodes - 1))
        {
            int pct = 30 + static_cast<int>((n * 60) / totalNodes);
            progressCb(pct, QString("Tessellating FBX mesh %1 of %2...").arg(n + 1).arg(totalNodes));
        }
    }

    ufbx_free_scene(scene);

    if (hasBounds)
    {
        result.xmin = minX; result.ymin = minY; result.zmin = minZ;
        result.xmax = maxX; result.ymax = maxY; result.zmax = maxZ;
    }
    else
    {
        result.xmin = -10.0; result.ymin = -10.0; result.zmin = -10.0;
        result.xmax = 10.0;  result.ymax = 10.0;  result.zmax = 10.0;
    }

    result.loadTimeMs = timer.elapsed();
    result.success = !result.components.isEmpty();

    if (progressCb)
    {
        progressCb(100, QString("FBX loaded in %1s (%2 parts, %3 triangles)")
                            .arg(result.loadTimeMs / 1000.0, 0, 'f', 2)
                            .arg(result.components.size())
                            .arg(result.totalTriangles));
    }

    return result.success;
}
