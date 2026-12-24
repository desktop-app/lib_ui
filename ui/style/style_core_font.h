// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/ui_fixed.h"

#include "base/basic_types.h"
#include "base/flags.h"

#include <QtGui/QFont>
#include <QtGui/QFontMetrics>


#include <cmath>

namespace style {

[[nodiscard]] const QString &SystemFontTag();
void SetCustomFont(const QString &font);

enum class FontFlag : uchar {
	Bold       = 0x01,
	Italic     = 0x02,
	Underline  = 0x04,
	StrikeOut  = 0x08,
	SubOrSuper = 0x10, // Subscript or superscript.
	Medium     = 0x20,

	Monospace  = 0x40,
};
inline constexpr bool is_flag_type(FontFlag) { return true; }
using FontFlags = base::flags<FontFlag>;

// As the system has them, SystemFontTag() is made as large as "Open Sans".
enum class NativeFont : uchar {
	Text,
	Rounded,
	Monospace,
};
[[nodiscard]] const QString &NativeFontTag(NativeFont type);

// The same for any family that is installed or loaded. The spacing, in pixels
// between letters, is asked for once for each font. The first one stays.
[[nodiscard]] QString NativeFontTag(
	const QString &family,
	Fn<float64(int size, FontFlags flags)> spacing = nullptr);

struct FontResolveResult {
	QFont font;
	float64 ascent = 0.;
	float64 height = 0.;
	int iascent = 0;
	int iheight = 0;
	int requestedFamily = 0;
	int requestedSize = 0;
	FontFlags requestedFlags;
	bool native = false;
};
[[nodiscard]] const FontResolveResult *FindAdjustResult(const QFont &font);

// WHY: a localization check sees every text cut with an ellipsis, so it
// can report phrases that do not fit; null outside such checks.
using ElisionObserver = void(*)(const QString &text, int width);
// It runs on any layout thread; removing it does not wait for running calls.
void SetElisionObserver(ElisionObserver observer);
[[nodiscard]] bool ElisionObserved();
void NotifyElided(const QString &text, int width);

} // namespace style

namespace style::internal {

void StartFonts();

void DestroyFonts();
int RegisterFontFamily(const QString &family);

inline constexpr auto kFontVariants = 0x41;

class Font;
using FontVariants = std::array<Font, kFontVariants>;

class FontData;
class Font final {
public:
	constexpr Font(Qt::Initialization = Qt::Uninitialized) {
	}
	Font(int size, FontFlags flags, const QString &family);
	Font(int size, FontFlags flags, int family);

	[[nodiscard]] FontData *operator->() const {
		return _data;
	}
	[[nodiscard]] FontData *get() const {
		return _data;
	}

	[[nodiscard]] operator bool() const {
		return _data != nullptr;
	}

	[[nodiscard]] operator const QFont &() const;

private:
	friend class FontData;
	friend class OwnedFont;

	FontData *_data = nullptr;

	void init(int size, FontFlags flags, int family, FontVariants *modified);
	friend void StartManager();

	explicit Font(FontData *data) : _data(data) {
	}
	Font(int size, FontFlags flags, int family, FontVariants *modified);

};

class FontData {
public:
	[[nodiscard]] int width(const QString &text) const {
		return int(std::ceil(_m.horizontalAdvance(text)));
	}
	[[nodiscard]] int width(const QString &text, int from, int to) const {
		return width(text.mid(from, to));
	}
	[[nodiscard]] int width(QChar ch) const {
		return int(std::ceil(_m.horizontalAdvance(ch)));
	}
	[[nodiscard]] QString elided(
		const QString &str,
		int width,
		Qt::TextElideMode mode = Qt::ElideRight) const;
	[[nodiscard]] const QFontMetricsF &metrics() const {
		return _m;
	}

	[[nodiscard]] Font bold(bool set = true) const;
	[[nodiscard]] Font medium() const;
	[[nodiscard]] Font italic(bool set = true) const;
	[[nodiscard]] Font underline(bool set = true) const;
	[[nodiscard]] Font strikeout(bool set = true) const;
	[[nodiscard]] Font suborsuper(bool set = true) const;
	[[nodiscard]] Font monospace(bool set = true) const;

	[[nodiscard]] int size() const;
	[[nodiscard]] FontFlags flags() const;
	[[nodiscard]] int family() const;

	QFont f;
	int height = 0;
	int ascent = 0;
	int descent = 0;
	int spacew = 0;
	int elidew = 0;

	Ui::Fixed fascent = 0;
	Ui::Fixed fleading = 0;

private:
	friend class OwnedFont;
	friend struct ResolvedFont;

	mutable FontVariants _modified;

	[[nodiscard]] Font otherFlagsFont(FontFlag flag, bool set) const;
	FontData(const FontResolveResult &data, FontVariants *modified);

	QFontMetricsF _m;
	int _size = 0;
	int _family = 0;
	FontFlags _flags = 0;
	bool _native = false;

};

inline bool operator==(const Font &a, const Font &b) {
	return a.get() == b.get();
}
inline bool operator!=(const Font &a, const Font &b) {
	return a.get() != b.get();
}

inline Font::operator const QFont &() const {
	Expects(_data != nullptr);

	return _data->f;
}

class OwnedFont final {
public:
	OwnedFont(const QString &custom, FontFlags flags, int size);
	OwnedFont(const OwnedFont &other)
	: _data(other._data) {
		_font._data = &_data;
	}

	OwnedFont &operator=(const OwnedFont &other) {
		_data = other._data;
		return *this;
	}

	[[nodiscard]] const Font &font() const {
		return _font;
	}
	[[nodiscard]] FontData *operator->() const {
		return _font.get();
	}
	[[nodiscard]] FontData *get() const {
		return _font.get();
	}

private:
	FontData _data;
	Font _font;

};

} // namespace style::internal
