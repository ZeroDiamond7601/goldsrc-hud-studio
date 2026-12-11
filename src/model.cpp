#include "studio.h"

#include <QRegularExpression>
#include <algorithm>

namespace hud {
namespace {

Bytes studioFile(const QString &path, bool sequenceGroup = false)
{
    const int header = sequenceGroup ? 76 : 244;
    Bytes bytes(path, header, sequenceGroup ? "IDSQ" : "IDST", 10);
    const int length = bytes.i32(72);
    if (length < header || length > bytes.data.size())
        bytes.fail("invalid declared file length");
    bytes.data.truncate(length);
    return bytes;
}

struct Table {
    int count, offset, stride;
    qint64 at(int index) const { return offset + qint64(index) * stride; }
};

Table table(const Bytes &bytes, qint64 address, int stride, const QString &what, int limit)
{
    const Table result{bytes.i32(address), bytes.i32(address + 4), stride};
    if (result.count > limit)
        bytes.fail(what + " has too many entries");
    bytes.check(result.offset, result.count, stride, what);
    return result;
}

void readTextures(Model &model, const Bytes &bytes)
{
    const auto textures = table(bytes, 180, 80, "texture table", 4096);
    for (int i = 0; i < textures.count; ++i) {
        const auto offset = textures.at(i);
        Texture texture{bytes.i32(offset + 68), bytes.i32(offset + 72), bytes.i32(offset + 64), {}, {}};
        const int pixels = bytes.i32(offset + 76);
        const qint64 size = qint64(texture.width) * texture.height;
        if (texture.width <= 0 || texture.height <= 0)
            bytes.fail("texture has invalid dimensions");
        bytes.check(pixels, size, 1, "texture pixels");
        const auto palette = pixels + size;
        bytes.check(palette, 256, 3, "texture palette");
        texture.pixels = QByteArray::fromRawData(bytes.data.constData() + pixels, size);
        texture.pixels.detach();
        for (int k = 0; k < 256; ++k) {
            const auto entry = palette + k * 3;
            const auto shade = 0.54 * bytes.u8(entry) + 0.34 * bytes.u8(entry + 1) + 0.12 * bytes.u8(entry + 2);
            texture.shades[k] = std::min(255, qRound(40 + 1.06 * shade));
        }
        model.info.textures.append(bytes.label(offset, 64));
        model.textures.append(std::move(texture));
    }

    const int refs = bytes.i32(192), families = bytes.i32(196), offset = bytes.i32(200);
    if (refs <= 0 || families <= 0 || refs > 4096 || families > 4096 || textures.count == 0)
        bytes.fail("missing or invalid textures or skin families");
    bytes.check(offset, qint64(refs) * families, 2, "skin table");
    for (int i = 0; i < families; ++i) {
        QList<int> skin;
        for (int n = 0; n < refs; ++n) {
            const int index = bytes.i16(offset + 2 * (qint64(i) * refs + n));
            if (index < 0 || index >= textures.count)
                bytes.fail("skin references an invalid texture");
            skin.append(index);
        }
        model.skins.append(std::move(skin));
    }
    model.info.skins = families;
}

QList<Vertex> readVectors(const Model &model, qint64 address)
{
    const auto &bytes = model.bytes;
    const int count = bytes.i32(address), boneOffset = bytes.i32(address + 4), vectors = bytes.i32(address + 8);
    if (count > 32768)
        bytes.fail("mesh has too many vertices or normals");
    bytes.check(boneOffset, count, 1, "vertex bone table");
    bytes.check(vectors, count, 12, "vertex coordinate table");
    QList<Vertex> result;
    for (int i = 0; i < count; ++i) {
        const auto at = vectors + qint64(i) * 12;
        const Vec vector{bytes.f32(at), bytes.f32(at + 4), bytes.f32(at + 8)};
        const int bone = bytes.u8(boneOffset + qint64(i));
        if (bone >= model.bones.size() || !vector.finite())
            bytes.fail("vertex or normal has an invalid bone or coordinate");
        result.append({vector, bone});
    }
    return result;
}

Geometry readGeometry(const Model &model, qint64 at, int &triangleBudget)
{
    const auto &bytes = model.bytes;
    Geometry geometry{readVectors(model, at + 80), readVectors(model, at + 92), {}};
    const auto meshes = table(bytes, at + 72, 20, "mesh table", 4096);
    for (int i = 0; i < meshes.count; ++i) {
        const auto meshAt = meshes.at(i);
        Mesh mesh{bytes.i32(meshAt + 8), {}};
        if (mesh.skinRef < 0 || mesh.skinRef >= model.skins.front().size())
            bytes.fail("mesh references an invalid skin slot");
        qint64 command = bytes.i32(meshAt + 4);
        while (true) {
            bytes.check(command, 1, 2, "triangle command");
            const int count = bytes.i16(command);
            command += 2;
            if (!count)
                break;
            const int corners = std::abs(count);
            bytes.check(command, corners, 8, "triangle strip or fan");
            if (corners < 3 || corners - 2 > triangleBudget)
                bytes.fail("invalid triangle strip or fan size");
            triangleBudget -= corners - 2;
            Corner first{}, before{}, previous{};
            for (int n = 0; n < corners; ++n, command += 8) {
                const Corner current{bytes.i16(command), bytes.i16(command + 2),
                                     bytes.i16(command + 4), bytes.i16(command + 6)};
                if (current.vertex < 0 || current.vertex >= geometry.vertices.size() ||
                    current.normal < 0 || current.normal >= geometry.normals.size())
                    bytes.fail("triangle references an invalid vertex or normal");
                if (n == 0)
                    first = current;
                if (n >= 2)
                    mesh.triangles.append({count < 0 ? first : before, previous, current});
                before = previous;
                previous = current;
            }
        }
        geometry.meshes.append(std::move(mesh));
    }
    return geometry;
}

int animationValue(const Bytes &bytes, qint64 at, int frame)
{
    while (true) {
        bytes.check(at, 1, 2, "animation run");
        const int valid = bytes.u8(at), total = bytes.u8(at + 1);
        if (!valid || valid > total)
            bytes.fail("invalid animation run");
        bytes.check(at + 2, valid, 2, "animation samples");
        if (frame < total)
            return bytes.i16(at + 2 * (1 + std::min(frame, valid - 1)));
        frame -= total;
        at += 2 * (valid + 1);
    }
}

Pose transform(const std::array<double, 6> &v)
{
    const double cx = std::cos(v[3]), sx = std::sin(v[3]);
    const double cy = std::cos(v[4]), sy = std::sin(v[4]);
    const double cz = std::cos(v[5]), sz = std::sin(v[5]);
    return {{{{cz * cy, sz * cy, -sy},
              {cz * sy * sx - sz * cx, sz * sy * sx + cz * cx, cy * sx},
              {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx}}},
            {v[0], v[1], v[2]}};
}

} // namespace

QString sibling(const QString &path, const QString &name)
{
    const auto directory = QFileInfo(path).absoluteDir();
    const auto exact = directory.filePath(name);
    if (QFileInfo(exact).isFile())
        return exact;
    for (const auto &entry : directory.entryList(QDir::Files))
        if (entry.compare(name, Qt::CaseInsensitive) == 0)
            return directory.filePath(entry);
    return exact;
}

std::shared_ptr<const Model> loadModel(const QString &path)
{
    auto model = std::make_shared<Model>();
    model->path = QFileInfo(path).absoluteFilePath();
    model->bytes = studioFile(model->path);
    const auto &bytes = model->bytes;
    const auto bones = table(bytes, 140, 112, "bone table", 256);
    const auto sequences = table(bytes, 164, 176, "sequence table", 16384);
    const auto groups = table(bytes, 172, 104, "sequence group table", 1024);
    const auto textures = table(bytes, 180, 80, "texture table", 4096);
    const auto parts = table(bytes, 204, 76, "body part table", 256);
    if (!bones.count || !parts.count)
        bytes.fail("missing bones or body parts");
    for (int i = 0; i < bones.count; ++i) {
        const auto at = bones.at(i);
        Bone bone{bytes.i32(at + 32), {}, {}};
        if (bone.parent < -1 || bone.parent >= i)
            bytes.fail("invalid bone parent");
        for (int j = 0; j < 6; ++j) {
            bone.values[j] = bytes.f32(at + 64 + j * 4);
            bone.scales[j] = bytes.f32(at + 88 + j * 4);
            if (!std::isfinite(bone.values[j]) || !std::isfinite(bone.scales[j]))
                bytes.fail("non-finite bone transform");
        }
        model->bones.append(bone);
    }

    for (int i = 0; i < groups.count; ++i)
        model->groups.append(bytes.label(groups.at(i) + 32, 64));
    for (int i = 0; i < sequences.count; ++i) {
        const auto at = sequences.at(i);
        const Sequence sequence{bytes.label(at, 32), bytes.i32(at + 56), bytes.i32(at + 156)};
        const Animation animation{bytes.i32(at + 124), bytes.i32(at + 120), bytes.i32(at + 68), bytes.i32(at + 72)};
        if (sequence.frames <= 0 || sequence.frames > 1000000 || sequence.group < 0 ||
            (sequence.group && sequence.group >= groups.count) || animation.blends <= 0 ||
            animation.blends > 256 || animation.motionBone < -1 || animation.motionBone >= bones.count)
            bytes.fail("invalid sequence descriptor");
        if (sequence.group == 0)
            bytes.check(animation.offset, qint64(bones.count) * animation.blends, 12, "animation table");
        model->info.sequences.append(sequence);
        model->animations.append(animation);
    }

    if (textures.count) {
        readTextures(*model, bytes);
    } else {
        const auto file = QFileInfo(path);
        const auto companion = sibling(model->path, file.completeBaseName() + "T." + file.suffix());
        if (!QFileInfo(companion).isFile())
            bytes.fail("missing texture companion " + QFileInfo(companion).fileName());
        readTextures(*model, studioFile(companion));
    }

    int triangleBudget = 500000;
    int variantBudget = 4096;
    for (int i = 0; i < parts.count; ++i) {
        const auto at = parts.at(i);
        const int count = bytes.i32(at + 64), base = bytes.i32(at + 68), offset = bytes.i32(at + 72);
        if (count <= 0 || count > variantBudget || base <= 0)
            bytes.fail("invalid body group descriptor");
        variantBudget -= count;
        bytes.check(offset, count, 112, "body group models");
        BodyPart part{bytes.label(at, 64), {}, base};
        QList<Geometry> variants;
        for (int n = 0; n < count; ++n) {
            const auto geometry = offset + qint64(n) * 112;
            part.variants.append(bytes.label(geometry, 64));
            variants.append(readGeometry(*model, geometry, triangleBudget));
        }
        model->body.append(std::move(variants));
        model->info.parts.append(std::move(part));
    }
    return model;
}

const ModelInfo &modelInfo(const Model &model) { return model.info; }

std::vector<Pose> Model::pose(int sequence, int frame) const
{
    const Animation *animation = nullptr;
    const Bytes *animationBytes = &bytes;
    Bytes companion;
    if (!animations.isEmpty()) {
        if (sequence < 0 || sequence >= animations.size())
            throw Error("Sequence is out of range.");
        const auto &description = info.sequences[sequence];
        if (frame < 0 || frame >= description.frames)
            throw Error("Frame is out of range for the selected sequence.");
        animation = &animations[sequence];
        if (description.group) {
            auto file = groups.at(description.group);
            file.replace('\\', '/');
            file = file.section('/', -1);
            if (file.isEmpty() || file == "." || file == ".." || file.contains(':'))
                bytes.fail("invalid animation companion name");
            const auto companionPath = sibling(path, file);
            if (!QFileInfo(companionPath).isFile())
                bytes.fail("missing animation companion " + file);
            companion = studioFile(companionPath, true);
            animationBytes = &companion;
        }
        animationBytes->check(animation->offset, bones.size() * animation->blends, 12, "animation table");
    } else if (sequence || frame) {
        throw Error("This model has no sequences. Use sequence and frame 0.");
    }

    std::vector<Pose> result;
    result.reserve(bones.size());
    for (int i = 0; i < bones.size(); ++i) {
        const auto &bone = bones[i];
        auto values = bone.values;
        if (animation) {
            const auto at = animation->offset + qint64(i) * 12;
            for (int axis = 0; axis < 6; ++axis) {
                const int offset = animationBytes->u16(at + axis * 2);
                if (offset)
                    values[axis] += bone.scales[axis] * animationValue(*animationBytes, at + offset, frame);
                if (i == animation->motionBone && axis < 3 && (animation->motionType & (1 << axis)))
                    values[axis] = 0;
            }
        }
        auto pose = transform(values);
        if (bone.parent >= 0) {
            const auto &parent = result[bone.parent];
            pose.position = parent.position + parent.rotate(pose.position);
            for (auto &axis : pose.axes)
                axis = parent.rotate(axis);
        }
        result.push_back(pose);
    }
    return result;
}

Defaults defaultsFor(const QString &path)
{
    auto base = QFileInfo(path).completeBaseName();
    base.remove(QRegularExpression("^[vpw]_", QRegularExpression::CaseInsensitiveOption));
    auto name = base.toLower().replace(QRegularExpression("[^a-z0-9_]+"), "_").left(24);
    name.remove(QRegularExpression("^_+|_+$"));
    if (name.isEmpty())
        name = "model";
    const auto characters = base.replace('_', ' ').trimmed().toUpper().toUcs4();
    auto label = QString::fromUcs4(characters.constData(), std::min<qsizetype>(characters.size(), 32));
    if (label.isEmpty())
        label = "MODEL";
    return {name, "weapon_" + name, label};
}

} // namespace hud
