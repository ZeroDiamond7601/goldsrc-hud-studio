#pragma once

#include "hud.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>
#include <array>
#include <bit>
#include <cmath>
#include <vector>

namespace hud {

class Bytes {
public:
    Bytes() = default;
    explicit Bytes(const QString &path, qint64 minimum = 0, QByteArrayView magic = {}, int version = 0)
        : name(QFileInfo(path).fileName())
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            fail(file.errorString());
        if (file.size() < minimum || file.size() > 128 * 1024 * 1024)
            fail("unsupported file size");
        data = file.readAll();
        if (data.size() != file.size() || data.size() < minimum)
            fail("could not read the complete file");
        if (!magic.empty() && (QByteArrayView(data).first(4) != magic || i32(4) != version))
            fail(QString("expected %1 version %2").arg(QString::fromLatin1(magic), QString::number(version)));
    }

    [[noreturn]] void fail(const QString &message) const { throw Error(name + ": " + message); }

    void check(qint64 offset, qint64 count, qint64 size = 1, const QString &what = "model data") const
    {
        if (offset < 0 || offset > data.size() || count < 0 || count > (data.size() - offset) / size)
            fail(what + " is outside the file");
    }

    int u8(qint64 offset) const { return static_cast<uchar>(data.constData()[offset]); }
    int u16(qint64 offset) const { return qFromLittleEndian<quint16>(data.constData() + offset); }
    int i16(qint64 offset) const { return qFromLittleEndian<qint16>(data.constData() + offset); }
    int i32(qint64 offset) const { return qFromLittleEndian<qint32>(data.constData() + offset); }
    float f32(qint64 offset) const { return std::bit_cast<float>(qFromLittleEndian<quint32>(data.constData() + offset)); }
    QString label(qint64 offset, qint64 length) const
    {
        QByteArrayView view(data.constData() + offset, length);
        const auto nul = view.indexOf('\0');
        return QString::fromLatin1(nul >= 0 ? view.first(nul) : view);
    }

    QByteArray data;
    QString name;
};

struct Vec {
    double x, y, z;
    Vec operator+(Vec v) const { return {x + v.x, y + v.y, z + v.z}; }
    Vec operator-(Vec v) const { return {x - v.x, y - v.y, z - v.z}; }
    Vec operator*(double scale) const { return {x * scale, y * scale, z * scale}; }
    double dot(Vec v) const { return x * v.x + y * v.y + z * v.z; }
    bool finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
};

struct Texture {
    int width, height, flags;
    QByteArray pixels;
    std::array<int, 256> shades;
};

struct Corner {
    int vertex, normal, u, v;
};

struct Vertex {
    Vec vector;
    int bone;
};

struct Mesh {
    int skinRef;
    QList<std::array<Corner, 3>> triangles;
};

struct Geometry {
    QList<Vertex> vertices, normals;
    QList<Mesh> meshes;
};

struct Bone {
    int parent;
    std::array<double, 6> values, scales;
};

struct Animation {
    int offset, blends, motionType, motionBone;
};

struct Pose {
    std::array<Vec, 3> axes;
    Vec position;
    Vec rotate(Vec v) const { return axes[0] * v.x + axes[1] * v.y + axes[2] * v.z; }
};

class Model {
public:
    std::vector<Pose> pose(int sequence, int frame) const;
    QString path;
    Bytes bytes;
    ModelInfo info;
    QList<Texture> textures;
    QList<QList<int>> skins;
    QList<QList<Geometry>> body;
    QList<Animation> animations;
    QStringList groups;
    QList<Bone> bones;
};

QString sibling(const QString &path, const QString &name);

} // namespace hud
