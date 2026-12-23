// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

namespace Ui {

// The background and the lines around the text of a field. The active line
// grows from `lineFrom` to both sides while the field gets focus or an error.
struct FieldFrame {
	int lineFrom = 0;
	bool focused = false;
	bool error = false;

	friend inline bool operator==(
		const FieldFrame &,
		const FieldFrame &) = default;
};

} // namespace Ui
