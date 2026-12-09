// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "emoji_config.h"

#include "ui/widgets/fields/input_field.h"
#include "emoji_suggestions_helper.h"
#include "base/bytes.h"
#include "base/openssl_help.h"
#include "base/parse_helper.h"
#include "base/debug_log.h"
#include "ui/style/style_core.h"
#include "ui/integration.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "styles/style_basic.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QFile>
#include <QtCore/QDir>

#include <crl/crl_async.h>

namespace Ui {
namespace Emoji {
namespace {

constexpr auto kUniversalSize = 72;
constexpr auto kImagesPerRow = 32;
constexpr auto kImageRowsPerSprite = 16;

constexpr auto kSetVersion = uint32(8);
constexpr auto kCacheVersion = uint32(10);
constexpr auto kMaxId = uint32(1 << 8);

#ifdef Q_OS_MACOS
constexpr auto kScaleForTouchBar = 150;
#endif

enum class ConfigResult {
	Invalid,
	BadVersion,
	Good,
};

// Right now we can't allow users of Ui::Emoji to create custom sizes.
// Any Instance::Instance() can invalidate Universal.id() and sprites.
// So all Instance::Instance() should happen before async generations.
class Instance {
public:
	explicit Instance(int size);

	bool cached() const;
	bool generating() const;
	void draw(QPainter &p, EmojiPtr emoji, int x, int y);
	void clearSprites();

private:
	void readCache();
	void generateCache();
	void checkUniversalImages();
	void setSprite(int index, QImage &&data);

	int _id = 0;
	int _size = 0;
	std::vector<QPixmap> _sprites;
	std::vector<bool> _cachedOnDisk;
	std::vector<bool> _neededSprites;
	base::binary_guard _generating;
	bool _unsupported = false;

};

auto SizeNormal = -1;
auto SizeLarge = -1;
auto SpritesCount = -1;

auto InstanceNormal = std::unique_ptr<Instance>();
auto InstanceLarge = std::unique_ptr<Instance>();
auto Universal = std::shared_ptr<UniversalImages>();
auto CanClearUniversal = false;
auto WaitingToSwitchBackToId = 0;
auto Updates = rpl::event_stream<>();

#ifdef Q_OS_MACOS
auto TouchbarSize = -1;
auto TouchbarInstance = std::unique_ptr<Instance>();
auto TouchbarEmoji = (Instance*)nullptr;
#endif

auto MainEmojiMap = std::map<int, QPixmap>();
auto OtherEmojiMap = base::flat_map<int, std::map<int, QPixmap>>();

int RowsCount(int index) {
	if (index + 1 < SpritesCount) {
		return kImageRowsPerSprite;
	}
	const auto count = internal::FullCount()
		- (index * kImagesPerRow * kImageRowsPerSprite);
	return (count / kImagesPerRow)
		+ ((count % kImagesPerRow) ? 1 : 0);
}

QString CacheFileNameMask(int size) {
	return "cache_" + QString::number(size) + '_';
}

QString CacheFilePath(int size, int index) {
	return internal::CacheFileFolder()
		+ '/'
		+ CacheFileNameMask(size)
		+ QString::number(index);
}

QString CurrentSettingPath() {
	return internal::CacheFileFolder() + "/current";
}

bool IsValidSetId(int id) {
	return (id == 0) || (id > 0 && id < kMaxId);
}

uint32 ComputeVersion(int id) {
	Expects(IsValidSetId(id));

	static_assert(kCacheVersion > 0 && kCacheVersion < (1 << 16));
	static_assert(kSetVersion > 0 && kSetVersion < (1 << 8));

	return uint32(kCacheVersion)
		| (uint32(kSetVersion) << 16)
		| (uint32(id) << 24);
}

int ReadCurrentSetId() {
	const auto path = CurrentSettingPath();
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return 0;
	}
	auto stream = QDataStream(&file);
	stream.setVersion(QDataStream::Qt_5_1);
	auto id = qint32(0);
	stream >> id;
	return (stream.status() == QDataStream::Ok && IsValidSetId(id))
		? id
		: 0;
}

void ApplyUniversalImages(std::shared_ptr<UniversalImages> images) {
	Universal = std::move(images);
	CanClearUniversal = false;
	MainEmojiMap.clear();
	OtherEmojiMap.clear();
	Updates.fire({});
}

void SwitchToSetPrepared(int id, std::shared_ptr<UniversalImages> images) {
	WaitingToSwitchBackToId = 0;

	auto setting = QFile(CurrentSettingPath());
	if (!id) {
		setting.remove();
	} else if (setting.open(QIODevice::WriteOnly)) {
		auto stream = QDataStream(&setting);
		stream.setVersion(QDataStream::Qt_5_1);
		stream << qint32(id);
	}
	ApplyUniversalImages(std::move(images));
}

[[nodiscard]] ConfigResult ValidateConfig(int id) {
	Expects(IsValidSetId(id));

	if (!id) {
		return ConfigResult::Good;
	}
	constexpr auto kSizeLimit = 65536;
	auto config = QFile(internal::SetDataPath(id) + "/config.json");
	if (!config.open(QIODevice::ReadOnly) || config.size() > kSizeLimit) {
		return ConfigResult::Invalid;
	}
	auto error = QJsonParseError{ 0, QJsonParseError::NoError };
	const auto document = QJsonDocument::fromJson(
		base::parse::stripComments(config.readAll()),
		&error);
	config.close();
	if (error.error != QJsonParseError::NoError) {
		return ConfigResult::Invalid;
	}
	if (document.object()["id"].toInt() != id) {
		return ConfigResult::Invalid;
	} else if (document.object()["version"].toInt() != kSetVersion) {
		return ConfigResult::BadVersion;
	}
	return ConfigResult::Good;
}

void ClearCurrentSetIdSync() {
	Expects(Universal != nullptr);

	const auto id = Universal->id();
	if (!id) {
		return;
	}

	const auto newId = 0;
	auto universal = std::make_shared<UniversalImages>(newId);
	universal->ensureLoaded();

	// Start loading the set when possible.
	ApplyUniversalImages(std::move(universal));
	WaitingToSwitchBackToId = id;
}

void SaveToFile(int id, const QImage &image, int size, int index) {
	Expects(image.bytesPerLine() == image.width() * 4);

	QFile f(CacheFilePath(size, index));
	if (!f.open(QIODevice::WriteOnly)) {
		if (!QDir::current().mkpath(internal::CacheFileFolder())
			|| !f.open(QIODevice::WriteOnly)) {
			LOG(("App Error: Could not open emoji cache '%1' for size %2_%3"
				).arg(f.fileName()
				).arg(size
				).arg(index));
			return;
		}
	}
	const auto write = [&](bytes::const_span data) {
		return f.write(
			reinterpret_cast<const char*>(data.data()),
			data.size()
		) == data.size();
	};
	const uint32 header[] = {
		uint32(ComputeVersion(id)),
		uint32(size),
		uint32(image.width()),
		uint32(image.height()),
	};
	const auto data = bytes::const_span(
		reinterpret_cast<const bytes::type*>(image.bits()),
		image.width() * image.height() * 4);
	if (!write(bytes::make_span(header))
		|| !write(data)
		|| !write(openssl::Sha256(bytes::make_span(header), data))
		|| false) {
		LOG(("App Error: Could not write emoji cache '%1' for size %2"
			).arg(f.fileName()
			).arg(size));
	}
}

[[nodiscard]] bool OpenValidCacheFile(
		QFile &file,
		int id,
		int size,
		int index,
		uint32 (&header)[4],
		int &width,
		int &height) {
	if (internal::CacheFileFolder().isEmpty()) {
		return false;
	}
	const auto rows = RowsCount(index);
	width = kImagesPerRow * size;
	height = rows * size;
	const auto fileSize = qint64(4 * sizeof(uint32))
		+ (qint64(width) * height * 4)
		+ openssl::kSha256Size;
	file.setFileName(CacheFilePath(size, index));
	if (!file.exists()
		|| file.size() != fileSize
		|| !file.open(QIODevice::ReadOnly)) {
		return false;
	}
	const auto readSize = qint64(sizeof(header));
	if (file.read(reinterpret_cast<char*>(header), readSize) != readSize
		|| header[0] != ComputeVersion(id)
		|| header[1] != uint32(size)
		|| header[2] != uint32(width)
		|| header[3] != uint32(height)) {
		return false;
	}
	return true;
}

[[nodiscard]] bool HasValidCacheFile(int id, int size, int index) {
	auto file = QFile();
	uint32 header[4] = { 0 };
	auto width = 0;
	auto height = 0;
	return OpenValidCacheFile(file, id, size, index, header, width, height);
}

QImage LoadFromFile(int id, int size, int index) {
	auto f = QFile();
	uint32 header[4] = { 0 };
	auto width = 0;
	auto height = 0;
	if (!OpenValidCacheFile(f, id, size, index, header, width, height)) {
		return QImage();
	}
	const auto read = [&](bytes::span data) {
		return f.read(
			reinterpret_cast<char*>(data.data()),
			data.size()
		) == data.size();
	};
	auto result = QImage(
		width,
		height,
		QImage::Format_ARGB32_Premultiplied);
	Assert(result.bytesPerLine() == width * 4);
	const auto data = bytes::make_span(
		reinterpret_cast<bytes::type*>(result.bits()),
		width * height * 4);
	auto signature = bytes::vector(openssl::kSha256Size);
	if (!read(data)
		|| !read(signature)
		//|| (bytes::compare(
		//	signature,
		//	openssl::Sha256(bytes::make_span(header), data)) != 0)
		|| false) {
		return QImage();
	}

	// This should remove a non necessary detach on Retina screens later.
	result.setDevicePixelRatio(style::DevicePixelRatio());

	crl::async([=, signature = std::move(signature)] {
		// This should not happen (invalid signature),
		// so we delay this check and fix only the next launch.
		const auto data = bytes::make_span(
			reinterpret_cast<const bytes::type*>(result.bits()),
			width * height * 4);
		const auto result = bytes::compare(
			signature,
			openssl::Sha256(bytes::make_span(header), data));
		if (result != 0) {
			QFile(CacheFilePath(size, index)).remove();
		}
	});
	return result;
}

std::vector<QImage> LoadSprites(int id) {
	Expects(IsValidSetId(id));
	Expects(SpritesCount > 0);

	auto result = std::vector<QImage>();
	const auto folder = (id != 0)
		? internal::SetDataPath(id) + '/'
		: QStringLiteral(":/gui/emoji/");
	const auto base = folder + "emoji_";
	return ranges::views::ints(
		0,
		SpritesCount
	) | ranges::views::transform([&](int index) {
		return base + QString::number(index + 1) + ".webp";
	}) | ranges::views::transform([](const QString &path) {
		return QImage(path, "WEBP").convertToFormat(
			QImage::Format_ARGB32_Premultiplied);
	}) | ranges::to_vector;
}

std::vector<QImage> LoadAndValidateSprites(int id) {
	Expects(IsValidSetId(id));
	Expects(SpritesCount > 0);

	const auto config = ValidateConfig(id);
	if (config != ConfigResult::Good) {
		return {};
	}
	auto result = LoadSprites(id);
	const auto sizes = ranges::views::ints(
		0,
		SpritesCount
	) | ranges::views::transform([](int index) {
		return QSize(
			kImagesPerRow * kUniversalSize,
			RowsCount(index) * kUniversalSize);
	});
	const auto good = ranges::views::zip_with(
		[](const QImage &data, QSize size) { return data.size() == size; },
		result,
		sizes);
	if (ranges::find(good, false) != end(good)) {
		return {};
	}
	return result;
}

[[nodiscard]] bool UniversalInUse() {
	// UniversalImages::generate() reads Universal sprites on a background
	// thread until active Instances finish caching.
	if ((InstanceNormal && InstanceNormal->generating())
		|| (InstanceLarge && InstanceLarge->generating())) {
		return true;
	}
#ifdef Q_OS_MACOS
	if (TouchbarInstance && TouchbarInstance->generating()) {
		return true;
	}
#endif // Q_OS_MACOS
	return false;
}

void ClearUniversalChecked() {
	Expects(InstanceNormal != nullptr && InstanceLarge != nullptr);

	if (Universal
		&& InstanceNormal->cached()
		&& InstanceLarge->cached()) {
		if (CanClearUniversal && !UniversalInUse()) {
			Universal->clear();
		}
		ClearIrrelevantCache();
	}
}

} // namespace

namespace internal {

QString CacheFileFolder() {
	return Integration::Instance().emojiCacheFolder();
}

QString SetDataPath(int id) {
	Expects(IsValidSetId(id) && id != 0);

	return CacheFileFolder() + "/set" + QString::number(id);
}

} // namespace internal

UniversalImages::UniversalImages(int id) : _id(id) {
	Expects(IsValidSetId(id));
}

int UniversalImages::id() const {
	return _id;
}

bool UniversalImages::ensureLoaded() {
	Expects(SpritesCount > 0);

	if (!_sprites.empty()) {
		return true;
	}
	_sprites = LoadAndValidateSprites(_id);
	return !_sprites.empty();
}

void UniversalImages::clear() {
	_sprites.clear();
}

void UniversalImages::draw(
		QPainter &p,
		EmojiPtr emoji,
		int size,
		int x,
		int y) const {
	Expects(emoji->sprite() < _sprites.size());

	const auto large = kUniversalSize;
	const auto &original = _sprites[emoji->sprite()];
	const auto data = original.bits();
	const auto stride = original.bytesPerLine();
	const auto format = original.format();
	const auto row = emoji->row();
	const auto column = emoji->column();
	auto single = QImage(
		data + (row * kImagesPerRow * large + column) * large * 4,
		large,
		large,
		stride,
		format
	).scaled(
		size,
		size,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation);
	single.setDevicePixelRatio(p.device()->devicePixelRatio());
	p.drawImage(x, y, single);
}

QImage UniversalImages::generate(int size, int index) const {
	Expects(size > 0);
	Expects(index < _sprites.size());

	const auto rows = RowsCount(index);
	const auto large = kUniversalSize;
	const auto &original = _sprites[index];
	const auto data = original.bits();
	const auto stride = original.bytesPerLine();
	const auto format = original.format();
	auto result = QImage(
		size * kImagesPerRow,
		size * rows,
		QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	{
		QPainter p(&result);
		for (auto y = 0; y != rows; ++y) {
			for (auto x = 0; x != kImagesPerRow; ++x) {
				const auto single = QImage(
					data + (y * kImagesPerRow * large + x) * large * 4,
					large,
					large,
					stride,
					format
				).scaled(
					size,
					size,
					Qt::IgnoreAspectRatio,
					Qt::SmoothTransformation);
				p.drawImage(
					x * size,
					y * size,
					single);
			}
		}
	}
	SaveToFile(_id, result, size, index);
	return result;
}

void Init() {
	internal::Init();

	// Pre-warm InstantReplaces trie on background thread.
	crl::async([] { InstantReplaces::Default(); });

	const auto count = internal::FullCount();
	const auto persprite = kImagesPerRow * kImageRowsPerSprite;
	SpritesCount = (count / persprite) + ((count % persprite) ? 1 : 0);

	SizeNormal = st::emojiSize * style::DevicePixelRatio();
	SizeLarge = int(style::ConvertScale(18 * 4 / 3., style::Scale())) * style::DevicePixelRatio();
	Universal = std::make_shared<UniversalImages>(ReadCurrentSetId());
	CanClearUniversal = false;

	InstanceNormal = std::make_unique<Instance>(SizeNormal);
	InstanceLarge = std::make_unique<Instance>(SizeLarge);

#ifdef Q_OS_MACOS
	if (style::Scale() != kScaleForTouchBar) {
		TouchbarSize = int(style::ConvertScale(18 * 4 / 3.,
			kScaleForTouchBar * style::DevicePixelRatio()));
		TouchbarInstance = nullptr;
		TouchbarEmoji = nullptr;
	} else {
		TouchbarSize = -1;
		TouchbarInstance = nullptr;
		TouchbarEmoji = InstanceLarge.get();
	}
#endif
}

void Clear() {
	MainEmojiMap.clear();
	OtherEmojiMap.clear();

	InstanceNormal = nullptr;
	InstanceLarge = nullptr;
#ifdef Q_OS_MACOS
	TouchbarSize = -1;
	TouchbarInstance = nullptr;
	TouchbarEmoji = nullptr;
#endif
}

void ClearIrrelevantCache() {
	Expects(SizeNormal > 0);
	Expects(SizeLarge > 0);

#ifdef Q_OS_MACOS
	const auto touchbarSize = TouchbarSize;
#endif // Q_OS_MACOS
	crl::async([=] {
		const auto folder = internal::CacheFileFolder();
		const auto list = QDir(folder).entryList(QDir::Files);
		const auto good1 = CacheFileNameMask(SizeNormal);
		const auto good2 = CacheFileNameMask(SizeLarge);
#ifdef Q_OS_MACOS
		const auto goodTouchbar = (touchbarSize > 0)
			? CacheFileNameMask(touchbarSize)
			: QString();
#endif // Q_OS_MACOS
		const auto good3full = CurrentSettingPath();
		for (const auto &name : list) {
			if (!name.startsWith(good1)
				&& !name.startsWith(good2)
#ifdef Q_OS_MACOS
				&& (goodTouchbar.isEmpty() || !name.startsWith(goodTouchbar))
#endif // Q_OS_MACOS
			) {
				const auto full = folder + '/' + name;
				if (full != good3full) {
					QFile(full).remove();
				}
			}
		}
	});
}

void ClearUnusedCache() {
	MainEmojiMap.clear();
	OtherEmojiMap.clear();

	if (InstanceNormal) {
		InstanceNormal->clearSprites();
	}
	if (InstanceLarge) {
		InstanceLarge->clearSprites();
	}
#ifdef Q_OS_MACOS
	if (TouchbarInstance) {
		TouchbarInstance->clearSprites();
	}
#endif // Q_OS_MACOS
	if (Universal && CanClearUniversal && !UniversalInUse()) {
		Universal->clear();
	}
}

int CurrentSetId() {
	Expects(Universal != nullptr);

	return Universal->id();
}

int NeedToSwitchBackToId() {
	return WaitingToSwitchBackToId;
}

void ClearNeedSwitchToId() {
	if (!WaitingToSwitchBackToId) {
		return;
	}
	WaitingToSwitchBackToId = 0;
	QFile(CurrentSettingPath()).remove();
}

void SwitchToSet(int id, Fn<void(bool)> callback) {
	Expects(IsValidSetId(id));

	if (Universal && Universal->id() == id) {
		callback(true);
		return;
	}
	crl::async([=] {
		auto universal = std::make_shared<UniversalImages>(id);
		if (!universal->ensureLoaded()) {
			crl::on_main([=] {
				callback(false);
			});
		} else {
			crl::on_main([=, universal = std::move(universal)]() mutable {
				SwitchToSetPrepared(id, std::move(universal));
				callback(true);
			});
		}
	});
}

bool SetIsReady(int id) {
	Expects(IsValidSetId(id));

	if (!id) {
		return true;
	}
	const auto folder = internal::SetDataPath(id) + '/';
	auto names = ranges::views::ints(
		0,
		SpritesCount + 1
	) | ranges::views::transform([](int index) {
		return index
			? "emoji_" + QString::number(index) + ".webp"
			: QString("config.json");
	});
	const auto bad = ranges::find_if(names, [&](const QString &name) {
		return !QFile(folder + name).exists();
	});
	return (bad == names.end());
}

rpl::producer<> Updated() {
	return Updates.events();
}

int GetSizeNormal() {
	Expects(SizeNormal > 0);

	return SizeNormal;
}

int GetSizeLarge() {
	Expects(SizeLarge > 0);

	return SizeLarge;
}

#ifdef Q_OS_MACOS
int GetSizeTouchbar() {
	return (style::Scale() == kScaleForTouchBar)
		? GetSizeLarge()
		: TouchbarSize;
}
#endif

One::One(
	const QString &id,
	EmojiPtr original,
	uint32 index,
	bool hasPostfix,
	bool colorizable,
	const CreationTag &)
: _id(id)
, _original(original)
, _index(index)
, _hasPostfix(hasPostfix)
, _colorizable(colorizable) {
	Expects(!_colorizable || !colored());
}

int One::variantsCount() const {
	return hasVariants() ? 5 : 0;
}

int One::variantIndex(EmojiPtr variant) const {
	return (variant - original());
}

EmojiPtr One::variant(int index) const {
	return (index >= 0 && index <= variantsCount()) ? (original() + index) : this;
}

QString IdFromOldKey(uint64 oldKey) {
	auto code = uint32(oldKey >> 32);
	auto code2 = uint32(oldKey & 0xFFFFFFFFLLU);
	if (!code && code2) {
		code = base::take(code2);
	}
	if ((code & 0xFFFF0000U) != 0xFFFF0000U) { // code and code2 contain the whole id
		auto result = QString();
		result.reserve(4);
		auto addCode = [&result](uint32 code) {
			if (auto high = (code >> 16)) {
				result.append(QChar(static_cast<ushort>(high & 0xFFFFU)));
			}
			result.append(QChar(static_cast<ushort>(code & 0xFFFFU)));
		};
		addCode(code);
		if (code2) addCode(code2);
		return result;
	}

	// old sequence
	auto sequenceIndex = int(code & 0xFFFFU);
	switch (sequenceIndex) {
	case 0: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7");
	case 1: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 2: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa6\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 3: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7\xe2\x80\x8d\xf0\x9f\x91\xa7");
	case 4: return QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 5: return QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7");
	case 6: return QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 7: return QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa6\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 8: return QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7\xe2\x80\x8d\xf0\x9f\x91\xa7");
	case 9: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 10: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa7");
	case 11: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa7\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 12: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa6\xe2\x80\x8d\xf0\x9f\x91\xa6");
	case 13: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa7\xe2\x80\x8d\xf0\x9f\x91\xa7");
	case 14: return QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xe2\x9d\xa4\xef\xb8\x8f\xe2\x80\x8d\xf0\x9f\x91\xa9");
	case 15: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xe2\x9d\xa4\xef\xb8\x8f\xe2\x80\x8d\xf0\x9f\x91\xa8");
	case 16: return QString::fromUtf8("\xf0\x9f\x91\xa9\xe2\x80\x8d\xe2\x9d\xa4\xef\xb8\x8f\xe2\x80\x8d\xf0\x9f\x92\x8b\xe2\x80\x8d\xf0\x9f\x91\xa9");
	case 17: return QString::fromUtf8("\xf0\x9f\x91\xa8\xe2\x80\x8d\xe2\x9d\xa4\xef\xb8\x8f\xe2\x80\x8d\xf0\x9f\x92\x8b\xe2\x80\x8d\xf0\x9f\x91\xa8");
	case 18: return QString::fromUtf8("\xf0\x9f\x91\x81\xe2\x80\x8d\xf0\x9f\x97\xa8");
	}
	return QString();
}

QVector<EmojiPtr> GetDefaultRecent() {
	const auto defaultRecent = {
		0xD83DDE02LLU,
		0xD83DDE18LLU,
		0x2764LLU,
		0xD83DDE0DLLU,
		0xD83DDE0ALLU,
		0xD83DDE01LLU,
		0xD83DDC4DLLU,
		0x263ALLU,
		0xD83DDE14LLU,
		0xD83DDE04LLU,
		0xD83DDE2DLLU,
		0xD83DDC8BLLU,
		0xD83DDE12LLU,
		0xD83DDE33LLU,
		0xD83DDE1CLLU,
		0xD83DDE48LLU,
		0xD83DDE09LLU,
		0xD83DDE03LLU,
		0xD83DDE22LLU,
		0xD83DDE1DLLU,
		0xD83DDE31LLU,
		0xD83DDE21LLU,
		0xD83DDE0FLLU,
		0xD83DDE1ELLU,
		0xD83DDE05LLU,
		0xD83DDE1ALLU,
		0xD83DDE4ALLU,
		0xD83DDE0CLLU,
		0xD83DDE00LLU,
		0xD83DDE0BLLU,
		0xD83DDE06LLU,
		0xD83DDC4CLLU,
		0xD83DDE10LLU,
		0xD83DDE15LLU,
	};
	auto result = QVector<EmojiPtr>();
	for (const auto oldKey : defaultRecent) {
		if (const auto emoji = FromOldKey(oldKey)) {
			result.push_back(emoji);
		}
	}
	return result;
}

const QPixmap &SinglePixmap(EmojiPtr emoji, int fontHeight) {
	const auto factor = style::DevicePixelRatio();
	auto &map = (fontHeight == st::normalFont->height * factor)
		? MainEmojiMap
		: OtherEmojiMap[fontHeight];
	auto i = map.find(emoji->index());
	if (i != end(map)) {
		return i->second;
	}
	auto image = QImage(
		SizeNormal + st::emojiPadding * factor * 2,
		fontHeight,
		QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(factor);
	image.fill(Qt::transparent);
	{
		QPainter p(&image);
		PainterHighQualityEnabler hq(p);
		Draw(
			p,
			emoji,
			SizeNormal,
			st::emojiPadding,
			(fontHeight - SizeNormal) / (2 * factor));
	}
	return map.emplace(
		emoji->index(),
		PixmapFromImage(std::move(image))
	).first->second;
}

void Draw(QPainter &p, EmojiPtr emoji, int size, int x, int y) {
#ifdef Q_OS_MACOS
	const auto s = (style::Scale() == kScaleForTouchBar)
		? SizeLarge
		: TouchbarSize;
	if (s > 0 && size == s) {
		if (!TouchbarEmoji && TouchbarSize > 0) {
			TouchbarInstance = std::make_unique<Instance>(TouchbarSize);
			TouchbarEmoji = TouchbarInstance.get();
		}
		TouchbarEmoji->draw(p, emoji, x, y);
		return;
	}
#endif
	if (size == SizeNormal) {
		InstanceNormal->draw(p, emoji, x, y);
	} else if (size == SizeLarge) {
		InstanceLarge->draw(p, emoji, x, y);
	} else {
		Unexpected("Size in Ui::Emoji::Draw.");
	}
}

Instance::Instance(int size) : _id(Universal->id()), _size(size) {
	Expects(Universal != nullptr);

	readCache();
	if (!cached()) {
		generateCache();
	}
}

bool Instance::cached() const {
	Expects(Universal != nullptr);

	return (Universal->id() == _id)
		&& (int(_cachedOnDisk.size()) == SpritesCount)
		&& ranges::all_of(_cachedOnDisk, [](bool v) { return v; });
}

bool Instance::generating() const {
	// WHY: the guard lives until the on_main() callback ends,
	// and in the last one cached() is already true.
	return !cached() && _generating.alive();
}

void Instance::draw(QPainter &p, EmojiPtr emoji, int x, int y) {
	if (_unsupported) {
		return;
	} else if (Universal && Universal->id() != _id) {
		_id = Universal->id();
		_unsupported = false;
		_generating = nullptr;
		readCache();
		if (!cached()) {
			generateCache();
		} else {
			ClearUniversalChecked();
		}
	}
	const auto sprite = emoji->sprite();
	Assert(sprite >= 0 && sprite < int(_sprites.size()));
	if (_sprites[sprite].isNull()) {
		if (_cachedOnDisk[sprite]) {
			auto image = LoadFromFile(_id, _size, sprite);
			if (!image.isNull()) {
				setSprite(sprite, std::move(image));
			} else {
				_cachedOnDisk[sprite] = false;
			}
		}
		if (_sprites[sprite].isNull()) {
			_neededSprites[sprite] = true;
			if (!_generating.alive()) {
				generateCache();
			}
			if (_unsupported) {
				return;
			}
			Assert(Universal != nullptr);
			Universal->draw(p, emoji, _size, x, y);
			return;
		}
	}
	p.drawPixmap(
		QPoint(x, y),
		_sprites[sprite],
		QRect(emoji->column() * _size, emoji->row() * _size, _size, _size));
}

void Instance::clearSprites() {
	for (auto i = 0; i != int(_sprites.size()); ++i) {
		if (i < int(_cachedOnDisk.size()) && _cachedOnDisk[i]) {
			_sprites[i] = QPixmap();
		}
	}
	std::fill(_neededSprites.begin(), _neededSprites.end(), false);
}

void Instance::readCache() {
	Expects(SpritesCount > 0);

	_sprites.assign(SpritesCount, QPixmap());
	_cachedOnDisk.assign(SpritesCount, false);
	_neededSprites.assign(SpritesCount, false);
	for (auto i = 0; i != SpritesCount; ++i) {
		if (HasValidCacheFile(_id, _size, i)) {
			_cachedOnDisk[i] = true;
		}
	}
}

void Instance::checkUniversalImages() {
	Expects(Universal != nullptr);

	if (_id != Universal->id()) {
		_id = Universal->id();
		_unsupported = false;
		_generating = nullptr;
		readCache();
	}
	if (!Universal->ensureLoaded()) {
		if (Universal->id() != 0) {
			ClearCurrentSetIdSync();
			_id = Universal->id();
			_unsupported = false;
			_generating = nullptr;
			readCache();
			if (!Universal->ensureLoaded()) {
				_unsupported = true;
			}
		} else {
			_unsupported = true;
		}
	}
}

void Instance::generateCache() {
	checkUniversalImages();
	if (_unsupported) {
		return;
	}

	const auto cachePath = internal::CacheFileFolder();
	if (cachePath.isEmpty()) {
		return;
	}
	auto index = -1;
	for (auto i = 0; i != SpritesCount; ++i) {
		if (!_cachedOnDisk[i]) {
			index = i;
			break;
		}
	}
	if (index < 0) {
		if (InstanceNormal && InstanceLarge && cached()) {
			ClearUniversalChecked();
		}
		return;
	}
	const auto size = _size;
	crl::async([
		=,
		universal = Universal,
		guard = _generating.make_guard()
	]() mutable {
		auto image = universal->generate(size, index);
		crl::on_main(std::move(guard), [
			=,
			image = std::move(image)
		]() mutable {
			if (universal != Universal) {
				return;
			}
			_cachedOnDisk[index] = true;
			if (_neededSprites[index]) {
				setSprite(index, std::move(image));
			}
			if (cached()) {
				ClearUniversalChecked();
			} else {
				generateCache();
			}
		});
	});
}

void Instance::setSprite(int index, QImage &&data) {
	Expects(index >= 0 && index < int(_sprites.size()));

	_sprites[index] = PixmapFromImage(std::move(data));
	_sprites[index].setDevicePixelRatio(style::DevicePixelRatio());
}

const std::shared_ptr<UniversalImages> &SourceImages() {
	return Universal;
}

void ClearSourceImages(const std::shared_ptr<UniversalImages> &images) {
	if (images == Universal) {
		CanClearUniversal = true;
		ClearUniversalChecked();
	}
}

void ReplaceSourceImages(std::shared_ptr<UniversalImages> images) {
	Expects(images != nullptr);

	if (Universal->id() == images->id()) {
		Universal = std::move(images);
	}
}

} // namespace Emoji
} // namespace Ui
