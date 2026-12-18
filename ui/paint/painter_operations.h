// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/assertion.h"
#include "base/basic_types.h"

#include <memory>
#include <span>

class QColor;
class QImage;
class QPainter;
class QPoint;
class QRect;
class QRectF;

namespace Ui {

struct LottieFrame;
struct LottieRequest;
struct LottieSource;

struct NativeVideoFrame {
	std::shared_ptr<void> buffer;
	Fn<bool()> request;
};

struct PainterOperations {
	Fn<bool(
		QRect rect,
		std::span<const QColor> colors,
		int shift,
		int radius)> drawStripes;
	Fn<bool(
		const QRect &target,
		const QImage &image,
		const QRect &source,
		const QColor &color)> drawEmojiMask;
	Fn<bool(
		QRect bounds,
		std::span<const QRectF> stars,
		QColor center,
		QColor edge)> drawStars;
	Fn<bool(QPoint at, const QImage &image)> drawFrame;
	Fn<bool(
		QRect target,
		const std::shared_ptr<void> &buffer,
		std::weak_ptr<NativeVideoFrame> &live)> drawNativeFrame;
	Fn<bool(
		const std::shared_ptr<LottieSource> &source,
		const LottieRequest &request,
		LottieFrame &frame)> drawLottie;
};

class PainterOperationsScope final {
public:
	PainterOperationsScope(
		QPainter &painter,
		not_null<const PainterOperations*> operations);
	~PainterOperationsScope();

	PainterOperationsScope(const PainterOperationsScope &) = delete;
	PainterOperationsScope &operator=(
		const PainterOperationsScope &) = delete;

	[[nodiscard]] static const PainterOperations *Lookup(
		const QPainter &painter);

private:
	inline static thread_local const PainterOperationsScope *Top = nullptr;

	const QPainter &_painter;
	const PainterOperations *_operations = nullptr;
	const PainterOperationsScope *_previous = nullptr;

};

inline PainterOperationsScope::PainterOperationsScope(
		QPainter &painter,
		not_null<const PainterOperations*> operations)
: _painter(painter)
, _operations(operations)
, _previous(Top) {
	Top = this;
}

inline PainterOperationsScope::~PainterOperationsScope() {
	Expects(Top == this);

	Top = _previous;
}

inline const PainterOperations *PainterOperationsScope::Lookup(
		const QPainter &painter) {
	for (auto scope = Top; scope; scope = scope->_previous) {
		if (&scope->_painter == &painter) {
			return scope->_operations;
		}
	}
	return nullptr;
}

} // namespace Ui
