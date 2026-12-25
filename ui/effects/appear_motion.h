// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/effects/animation_value.h"

namespace Ui {

// How something is shown over the rest, an empty one is the usual way.
struct AppearMotion {
	crl::time duration = 0;
	anim::transition curve;
	crl::time fadeDuration = 0;
	float64 startScale = 1.;
	int startLower = 0;

	[[nodiscard]] bool empty() const {
		return !duration || !curve;
	}
};

} // namespace Ui
