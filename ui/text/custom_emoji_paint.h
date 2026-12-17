// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

class QColor;
class QImage;
class QRect;

namespace Ui::CustomEmoji {

class MaskPainter {
public:
	[[nodiscard]] virtual bool drawEmojiMask(
		const QRect &target,
		const QImage &image,
		const QRect &source,
		const QColor &color) = 0;

protected:
	~MaskPainter() = default;

};

} // namespace Ui::CustomEmoji
