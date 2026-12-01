#ifndef FBXLOADER_H
#define FBXLOADER_H

#include <QString>
#include <functional>
#include <atomic>
#include "modeltypes.h"

class FbxLoader
{
public:
    FbxLoader();
    ~FbxLoader();

    bool load(const QString &filePath,
              ModelLoadResult &result,
              const std::function<void(int percent, const QString &text)> &progressCb = nullptr,
              const std::atomic<bool> *cancelled = nullptr);
};

#endif // FBXLOADER_H
