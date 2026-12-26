// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include <QtCore/QRect>

class QPainter;

namespace Ui {

enum class PopupBackdropKind {
	Painted, // By the app, the popup adds its own shadow as usual.
	Shown, // By the system below the shown part, with a shadow.
	Window, // By the system below the whole window, with its own corners
	        // and shadow. The popup has no paddings around it then.
};

// What is seen behind the content of a popup window. The popup paints no
// background of its own then.
class PopupBackdrop {
public:
	struct State {
		QRect shown; // In the window. It grows while the popup opens.
		int radius = 0;

		// Of the whole window, if the backdrop is not Painted. The popup
		// paints its content at full opacity then.
		float64 opacity = 1.;

		// Whether the system adds it. The popup paints its own along the
		// menu when something with a shadow of its own is shown beside it.
		bool shadow = true;
	};

	virtual ~PopupBackdrop() = default;

	[[nodiscard]] virtual PopupBackdropKind kind() const = 0;

	// Before the popup is shown and in each frame that changes this.
	virtual void update(const State &state) = 0;

	// Below everything else, only for PopupBackdropKind::Painted.
	virtual void paint(QPainter &p, const State &state) {
	}

};

} // namespace Ui
