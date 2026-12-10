// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/weak_ptr.h"

class QWindow;

namespace Ui {

class WindowFrames;

class FrameRequester final : public base::has_weak_ptr {
public:
	explicit FrameRequester(Fn<void()> callback);

	void request(not_null<QWindow*> window);

private:
	friend class WindowFrames;

	Fn<void()> _callback;

};

} // namespace Ui
