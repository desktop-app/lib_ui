// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/basic_types.h"

#include <crl/crl_time.h>
#include <QtCore/QByteArray>
#include <QtCore/QRect>
#include <QtGui/QColor>

namespace Ui {

struct LottieSource {
	QByteArray content;
	Fn<void()> repaint;
};

struct LottieRequest {
	QRect target;
	QColor tint;
	crl::time now = 0;
	bool paused = false;
	bool first = false;
	bool last = false;
	bool lastOnWrap = false;
	bool highQuality = false;
};

struct LottieFrame {
	int index = -1;
	int count = 0;
	crl::time next = 0;
	crl::time duration = 0;
};

} // namespace Ui
