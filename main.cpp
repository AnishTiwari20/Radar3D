#include "mainwindow.h"
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDebug>

static QString resolveStepFile(const QString &defaultName)
{
    const QStringList candidatePaths = {
        defaultName,
        QDir::currentPath() + "/" + defaultName,
        QCoreApplication::applicationDirPath() + "/" + defaultName,
        QCoreApplication::applicationDirPath() + "/../Radar3DViewer/" + defaultName,
        QCoreApplication::applicationDirPath() + "/../STEP/" + defaultName,
        QCoreApplication::applicationDirPath() + "/../../STEP/" + defaultName,
        "../Radar3DViewer/" + defaultName,
        "STEP/" + defaultName,
        "../STEP/" + defaultName,
        "../../STEP/" + defaultName,
        "/mnt/hgfs/VM_SHARED/3D_Model/STEP/" + defaultName,
        "/mnt/hgfs/VM_SHARED-2/3D_Model/STEP/" + defaultName,
        "/mnt/hgfs/VM_SHARED/STEP/" + defaultName,
        "D:/VM_SHARED/3D_Model/STEP/" + defaultName
    };

    for (const QString &path : candidatePaths)
    {
        if (QFile::exists(path))
        {
            return QFileInfo(path).absoluteFilePath();
        }
    }

    return QString();
}

int main(int argc, char *argv[])
{
#if defined(Q_OS_LINUX) || defined(Q_OS_UNIX)
    QCoreApplication::setAttribute(Qt::AA_X11InitThreads);
#endif

    QApplication a(argc, argv);

    MainWindow w;
    w.show();

    QString fileName;
    if (argc > 1)
    {
        fileName = QString::fromLocal8Bit(argv[1]);
    }
    else
    {
        fileName = resolveStepFile("3d_f2822_30t_50t_en_co.step");
    }

    if (!fileName.isEmpty() && QFile::exists(fileName))
    {
        w.loadStepFile(fileName);
    }
    else
    {
        // Automatically prompt the user to choose any STEP CAD file
        w.openFileDialog();
    }

    return a.exec();
}
