// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/platform/win/ui_window_win.h"

#include "ui/inactive_press.h"
#include "ui/platform/win/ui_window_title_win.h"
#include "ui/platform/win/ui_windows_direct_manipulation.h"
#include "ui/platform/ui_platform_utility.h"
#include "ui/widgets/rp_window.h"
#include "ui/widgets/elastic_scroll.h"
#include "ui/qt_object_factory.h"
#include "ui/ui_utility.h"
#include "base/platform/win/base_windows_safe_library.h"
#include "base/platform/base_platform_info.h"
#include "base/event_filter.h"
#include "base/integration.h"
#include "base/invoke_queued.h"
#include "base/debug_log.h"
#include "styles/palette.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtCore/QPoint>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QStyleFactory>
#include <QtWidgets/QApplication>
#include <qpa/qplatformnativeinterface.h>
#include <qpa/qwindowsysteminterface.h>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <private/qhighdpiscaling_p.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformwindow.h>
#include <qpa/qplatformwindow_p.h>
#endif // Qt >= 6.0.0

#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>

Q_DECLARE_METATYPE(QMargins);

namespace Ui::Platform {
namespace {

constexpr auto kMaxGeometryDeliveries = 4;

constexpr auto kDWMWCP_ROUND = DWORD(2);
constexpr auto kDWMWCP_DONOTROUND = DWORD(1);
constexpr auto kDWMWA_WINDOW_CORNER_PREFERENCE = DWORD(33);
constexpr auto kDWMWA_CAPTION_COLOR = DWORD(35);
constexpr auto kDWMWA_TEXT_COLOR = DWORD(36);

// Undocumented messages of classic (unthemed) caption painting.
constexpr auto kWM_NCUAHDRAWCAPTION = UINT(0x00AE);
constexpr auto kWM_NCUAHDRAWFRAME = UINT(0x00AF);

UINT(__stdcall *GetDpiForWindow)(_In_ HWND hwnd);

int(__stdcall *GetSystemMetricsForDpi)(
	_In_ int nIndex,
	_In_ UINT dpi);

BOOL(__stdcall *AdjustWindowRectExForDpi)(
	_Inout_ LPRECT lpRect,
	_In_ DWORD dwStyle,
	_In_ BOOL bMenu,
	_In_ DWORD dwExStyle,
	_In_ UINT dpi);

[[nodiscard]] bool GetDpiForWindowSupported() {
	static const auto Result = [&] {
#define LOAD_SYMBOL(lib, name) base::Platform::LoadMethod(lib, #name, name)
		const auto user32 = base::Platform::SafeLoadLibrary(L"User32.dll");
		return LOAD_SYMBOL(user32, GetDpiForWindow);
#undef LOAD_SYMBOL
	}();
	return Result;
}

[[nodiscard]] bool GetSystemMetricsForDpiSupported() {
	static const auto Result = [&] {
#define LOAD_SYMBOL(lib, name) base::Platform::LoadMethod(lib, #name, name)
		const auto user32 = base::Platform::SafeLoadLibrary(L"User32.dll");
		return LOAD_SYMBOL(user32, GetSystemMetricsForDpi);
#undef LOAD_SYMBOL
	}();
	return Result;
}

[[nodiscard]] bool AdjustWindowRectExForDpiSupported() {
	static const auto Result = [&] {
#define LOAD_SYMBOL(lib, name) base::Platform::LoadMethod(lib, #name, name)
		const auto user32 = base::Platform::SafeLoadLibrary(L"User32.dll");
		return LOAD_SYMBOL(user32, AdjustWindowRectExForDpi);
#undef LOAD_SYMBOL
	}();
	return Result;
}

[[nodiscard]] bool IsCompositionEnabled() {
	auto result = BOOL(FALSE);
	const auto success = (DwmIsCompositionEnabled(&result) == S_OK);
	return success && result;
}

[[nodiscard]] HWND FindTaskbarWindow(LPRECT rcMon = nullptr) {
	HWND hTaskbar = nullptr;
	RECT rcTaskbar, rcMatch;

	while ((hTaskbar = FindWindowEx(
		nullptr,
		hTaskbar,
		L"Shell_TrayWnd",
		nullptr)) != nullptr) {
		if (!rcMon) {
			break; // OK, return first found
		}
		if (GetWindowRect(hTaskbar, &rcTaskbar)
			&& IntersectRect(&rcMatch, &rcTaskbar, rcMon)) {
			break; // OK, taskbar match monitor
		}
	}

	return hTaskbar;
}

[[nodiscard]] bool IsTaskbarAutoHidden(
		LPRECT rcMon = nullptr,
		PUINT pEdge = nullptr) {
	HWND hTaskbar = FindTaskbarWindow(rcMon);
	if (!hTaskbar) {
		if (pEdge) {
			*pEdge = (UINT)-1;
		}
		return false;
	}

	APPBARDATA state = {sizeof(state), hTaskbar};
	APPBARDATA pos = {sizeof(pos), hTaskbar};

	LRESULT lState = SHAppBarMessage(ABM_GETSTATE, &state);
	bool bAutoHidden = (lState & ABS_AUTOHIDE);

	if (SHAppBarMessage(ABM_GETTASKBARPOS, &pos)) {
		if (pEdge) {
			*pEdge = pos.uEdge;
		}
	} else {
		DEBUG_LOG(("Failed to get taskbar pos"));
		if (pEdge) {
			*pEdge = ABE_BOTTOM;
		}
	}

	return bAutoHidden;
}

// Qt 6 dropped "WindowsCustomMargins" property for native interface.
void SetCustomMargins(not_null<QWindow*> window, QMargins margins) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	if (window->flags() & Qt::FramelessWindowHint) {
		return; // Qt refuses custom margins on frameless windows.
	}
	using namespace QNativeInterface::Private;
	if (const auto native = window->nativeInterface<QWindowsWindow>()) {
		native->setCustomMargins(margins);
	}
#else // Qt >= 6.0.0
	if (const auto native = QGuiApplication::platformNativeInterface()) {
		native->setWindowProperty(
			window->handle(),
			"WindowsCustomMargins",
			QVariant::fromValue<QMargins>(margins));
	}
#endif // Qt >= 6.0.0
}

[[nodiscard]] Qt::KeyboardModifiers LookupModifiers() {
	const auto check = [](int key) {
		return (GetKeyState(key) & 0x8000) != 0;
	};

	auto result = Qt::KeyboardModifiers();
	if (check(VK_SHIFT)) {
		result |= Qt::ShiftModifier;
	}
	// NB AltGr key (i.e., VK_RMENU on some keyboard layout) is not handled.
	if (check(VK_RMENU) || check(VK_MENU)) {
		result |= Qt::AltModifier;
	}
	if (check(VK_CONTROL)) {
		result |= Qt::ControlModifier;
	}
	if (check(VK_LWIN) || check(VK_RWIN)) {
		result |= Qt::MetaModifier;
	}
	return result;
}

[[nodiscard]] QSize MaximizedBorder(uint dpi) {
	const auto metric = [&](int index) {
		return (GetSystemMetricsForDpiSupported() && dpi)
			? GetSystemMetricsForDpi(index, dpi)
			: GetSystemMetrics(index);
	};
	const auto padding = metric(SM_CXPADDEDBORDER);
	return QSize(
		metric(SM_CXSIZEFRAME) + padding,
		metric(SM_CYSIZEFRAME) + padding);
}

} // namespace

WindowHelper::WindowHelper(not_null<RpWidget*> window)
: BasicWindowHelper(window)
, NativeEventFilter(window)
, _title(Ui::CreateChild<TitleWidget>(window.get()))
, _body(Ui::CreateChild<RpWidget>(window.get())) {
	init();
}

WindowHelper::~WindowHelper() = default;

void WindowHelper::initInWindow(not_null<RpWindow*> window) {
	_title->initInWindow(window);
}

not_null<RpWidget*> WindowHelper::body() {
	return _body;
}

RpWidget *WindowHelper::titleWidget() {
	return _title.get();
}

QMargins WindowHelper::frameMargins() {
	return _title->isHidden()
		? BasicWindowHelper::nativeFrameMargins()
		: QMargins{ 0, _title->height(), 0, 0 };
}

QRect WindowHelper::fitFrameInWorkArea(
		QRect body,
		QRect space,
		not_null<const QScreen*> screen) const {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	if (!_handle
		|| (_title->isHidden()
			? !::Platform::IsWindows11OrGreater()
			: !nativeResize())) {
		return body;
	}
	const auto platform = screen->handle();
	const auto work = platform->availableGeometry();
	const auto dpi = uint(qRound(platform->logicalDpi().first));
	const auto border = int(
		(dpi + USER_DEFAULT_SCREEN_DPI / 2) / USER_DEFAULT_SCREEN_DPI);
	const auto title = titleHeight();
	auto caption = 0;
	if (_title->isHidden()) {
		auto r = RECT();
		const auto style = GetWindowLongPtr(_handle, GWL_STYLE);
		const auto styleEx = GetWindowLongPtr(_handle, GWL_EXSTYLE);
		if (!AdjustWindowRectExForDpiSupported()
			|| !dpi
			|| !AdjustWindowRectExForDpi(&r, style, false, styleEx, dpi)) {
			return body;
		}
		caption = -r.top;
	}
	const auto minimum = QSize(
		window()->minimumWidth(),
		_minimumBodyHeight.value_or(window()->minimumHeight() - title)
	).expandedTo({ 1, 1 });
	const auto frame = [&](QRect rect) {
		return QHighDpi::toNativeGlobalPosition(
			rect.marginsAdded({ 0, title, 0, 0 }),
			screen.get()
		).marginsAdded({ border, caption, border, border });
	};
	// Qt rounds position and size apart, so step one pixel at a time.
	auto result = body;
	while (frame(result).left() < work.left()) {
		result.translate(1, 0);
	}
	while (result.right() > space.right()
		|| frame(result).right() > work.right()) {
		const auto moved = result.translated(-1, 0);
		if (moved.left() >= space.left()
			&& frame(moved).left() >= work.left()) {
			result = moved;
		} else if (result.width() > minimum.width()) {
			result.setWidth(result.width() - 1);
		} else {
			result = QRect(body.x(), result.y(), body.width(), result.height());
			break;
		}
	}
	while (frame(result).bottom() > work.bottom()) {
		const auto moved = result.translated(0, -1);
		// The caption in space is rounded, so check the native one too.
		if (moved.top() >= space.top()
			&& frame(moved).top() >= work.top()) {
			result = moved;
		} else if (result.height() > minimum.height()) {
			result.setHeight(result.height() - 1);
		} else {
			result = QRect(result.x(), body.y(), result.width(), body.height());
			break;
		}
	}
	return result;
#else // Qt >= 6.0.0
	return body;
#endif // Qt >= 6.0.0
}

int WindowHelper::additionalContentPadding() const {
	return _title->isHidden() ? 0 : _title->additionalPadding();
}

rpl::producer<int> WindowHelper::additionalContentPaddingValue() const {
	return rpl::combine(
		_title->shownValue(),
		_title->additionalPaddingValue()
	) | rpl::map([](bool shown, int padding) {
		return shown ? padding : 0;
	}) | rpl::distinct_until_changed();
}

void WindowHelper::setTitle(const QString &title) {
	_title->setText(title);

	// Windows shows them as FSI and PDI in squares(!)
	window()->setWindowTitle(QString(title)
		.replace(QChar(0x2068), QString())
		.replace(QChar(0x2069), QString()));
}

void WindowHelper::setTitleStyle(const style::WindowTitle &st) {
	_title->setStyle(st);
	updateWindowFrameColors();
}

void WindowHelper::setNativeFrame(bool enabled) {
	_title->setVisible(!enabled);
	if (_handle) {
		updateShadow();
		updateCornersRounding();
		updateMargins();
		updateWindowFrameColors();
		fixMaximizedWindow();
		SetWindowPos(
			_handle,
			0,
			0,
			0,
			0,
			0,
			(SWP_FRAMECHANGED
				| SWP_NOMOVE
				| SWP_NOSIZE
				| SWP_NOZORDER
				| SWP_NOACTIVATE));
	}
}

void WindowHelper::updateShadow() {
	if (!_handle || _title->isHidden() || nativeResize()) {
		_shadow.reset();
		return;
	}
	_shadow.emplace(window(), st::windowShadowFg->c);
	_shadow->setResizeEnabled(!fixedSize());
	using Change = WindowShadow::Change;
	const auto noShadowStates = (Qt::WindowMinimized | Qt::WindowMaximized);
	if ((window()->windowState() & noShadowStates) || window()->isHidden()) {
		_shadow->update(Change::Hidden);
	} else {
		_shadow->update(Change::Moved | Change::Resized | Change::Shown);
	}
}

void WindowHelper::updateCornersRounding() {
	if (!_handle) {
		return;
	} else if (!::Platform::IsWindows8OrGreater()) {
		if (_cornersRoundingScheduled) {
			return;
		}
		_cornersRoundingScheduled = true;
		InvokeQueued(window().get(), [=] {
			_cornersRoundingScheduled = false;
			if (!_handle) {
				return;
			}
			const auto rounded = !_title->isHidden()
				&& IsThemeActive()
				&& !IsZoomed(_handle)
				&& !IsIconic(_handle)
				&& !_isFullScreen;
			if (!rounded) {
				if (_roundedRegionRadius
					&& SetWindowRgn(_handle, nullptr, TRUE)) {
					_roundedRegionSize = QSize();
					_roundedRegionRadius = 0;
				}
				return;
			}
			auto rect = RECT();
			if (!GetWindowRect(_handle, &rect)) {
				return;
			}
			const auto size = QSize(
				rect.right - rect.left,
				rect.bottom - rect.top);
			if (size.isEmpty()) {
				return;
			}
			const auto radius = qMax(
				1,
				qRound(st::boxRadius * window()->devicePixelRatioF()));
			if (_roundedRegionSize == size
				&& _roundedRegionRadius == radius) {
				auto regionRect = RECT();
				if (GetWindowRgnBox(_handle, &regionRect) == COMPLEXREGION) {
					return;
				}
			}
			// GDI excludes the final row and column of a rounded rectangle.
			auto region = CreateRoundRectRgn(
				0,
				0,
				size.width() + 1,
				size.height() + 1,
				2 * radius,
				2 * radius);
			if (!region) {
				return;
			}
			const auto destroyRegion = gsl::finally([&] {
				if (region) {
					DeleteObject(region);
				}
			});
			if (SetWindowRgn(_handle, region, TRUE)) {
				// Windows owns the region after a successful SetWindowRgn.
				region = nullptr;
				_roundedRegionSize = size;
				_roundedRegionRadius = radius;
			}
		});
		return;
	} else if (!::Platform::IsWindows11OrGreater()) {
		return;
	}
	const auto preference = (_isFullScreen || _isMaximizedAndTranslucent)
		? kDWMWCP_DONOTROUND
		: kDWMWCP_ROUND;
	DwmSetWindowAttribute(
		_handle,
		kDWMWA_WINDOW_CORNER_PREFERENCE,
		&preference,
		sizeof(preference));
}

void WindowHelper::setMinimumSize(QSize size) {
	_minimumBodyHeight = size.height();
	window()->setMinimumSize(size.width(), titleHeight() + size.height());
}

void WindowHelper::setFixedSize(QSize size) {
	_minimumBodyHeight = _maximumBodyHeight = size.height();
	window()->setFixedSize(size.width(), titleHeight() + size.height());
	_title->setResizeEnabled(false);
	if (_shadow) {
		_shadow->setResizeEnabled(false);
	}
}

void WindowHelper::setGeometry(QRect rect) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	if (_handle
		&& !_isFullScreen
		&& !IsZoomed(_handle)
		&& !IsIconic(_handle)
		&& ((window()->maximumWidth() == QWIDGETSIZE_MAX
				&& window()->maximumHeight() == QWIDGETSIZE_MAX)
			|| nativeMoveExclusive(rect))) {
		if (const auto cloaked = cloakForPlacement()) {
			const auto held = std::exchange(
				_cloakedForPlacement,
				_cloakedForPlacement || !window()->isHidden());
			const auto guard = gsl::finally([&] {
				_cloakedForPlacement = held;
				if (*cloaked) {
					updateCloaking();
				}
			});
			window()->setGeometry(moveNativeWindow(rect));
			return;
		}
	}
#endif // Qt >= 6.0.0
	SetGeometryAndScreen(
		window(),
		rect.marginsAdded({ 0, titleHeight(), 0, 0 }));
}

void WindowHelper::showFullScreen() {
	if (!_isFullScreen) {
		_isFullScreen = true;
		updateCornersRounding();
		updateCloaking();
	}
	window()->showFullScreen();
}

void WindowHelper::showNormal() {
	window()->showNormal();
	if (_isFullScreen) {
		_isFullScreen = false;
		updateMargins();
		updateCornersRounding();
		updateCloaking();
	}
}

auto WindowHelper::hitTestRequests() const
-> rpl::producer<not_null<HitTestRequest*>> {
	return _hitTestRequests.events();
}

rpl::producer<HitTestResult> WindowHelper::systemButtonOver() const {
	return _systemButtonOver.events();
}

rpl::producer<HitTestResult> WindowHelper::systemButtonDown() const {
	return _systemButtonDown.events();
}

auto WindowHelper::systemCommandRequests() const
-> rpl::producer<not_null<SystemCommandRequest*>> {
	return _systemCommandRequests.events();
}

void WindowHelper::overrideSystemButtonOver(HitTestResult button) {
	_systemButtonOver.fire_copy(button);
}

void WindowHelper::overrideSystemButtonDown(HitTestResult button) {
	_systemButtonDown.fire_copy(button);
}

void WindowHelper::init() {
	_title->show();

	window()->winIdValue() | rpl::on_next([=](WId winId) {
		const auto handle = reinterpret_cast<HWND>(winId);
		if (_handle != handle) {
			_roundedRegionSize = QSize();
			_roundedRegionRadius = 0;
		}
		_handle = handle;

		if (_handle) {
			_dpi = GetDpiForWindowSupported()
				? GetDpiForWindow(_handle)
				: 0;
			updateWindowFrameColors();
			updateShadow();
			updateCornersRounding();
			updateMargins();
			if (window()->isHidden()) {
				enableCloakingForHidden();
			}
		}
	}, window()->lifetime());

	style::PaletteChanged(
	) | rpl::on_next([=] {
		if (_shadow) {
			_shadow->setColor(st::windowShadowFg->c);
		}
		updateWindowFrameColors();
		Ui::ForceFullRepaint(window());
	}, window()->lifetime());

	const auto queueSizeConstraintsUpdate = [=] {
		InvokeQueued(_title, [=] {
			if (_title->isHidden() || (_handle && IsIconic(_handle))) {
				return;
			}
			const auto qwindow = window()->windowHandle();
			// Wait for QWidget to receive the native size before changing limits.
			if (!window()->isHidden()
				&& qwindow
				&& window()->size() != qwindow->size()) {
				return;
			}
			updateSizeConstraints();
		});
	};

	rpl::combine(
		window()->sizeValue(),
		_title->heightValue(),
		_title->shownValue()
	) | rpl::on_next([=](
			QSize size,
			int titleHeight,
			bool titleShown) {
		_body->setGeometry(
			0,
			titleShown ? titleHeight : 0,
			size.width(),
			size.height() - (titleShown ? titleHeight : 0));
		if (titleShown) {
			queueSizeConstraintsUpdate();
		}
	}, _body->lifetime());

	_dpi.value() | rpl::on_next([=](uint dpi) {
		updateMargins();
		if (!::Platform::IsWindows8OrGreater()) {
			updateCornersRounding();
		}
	}, window()->lifetime());

	if (_handle && !::Platform::IsWindows8OrGreater()) {
		SetWindowTheme(_handle, L" ", L" ");
		QApplication::setStyle(QStyleFactory::create("Windows"));
	}

	const auto handleStateChanged = [=](Qt::WindowState state) {
		if (fixedSize() && (state & Qt::WindowMaximized)) {
			crl::on_main(window().get(), [=] {
				window()->setWindowState(
					window()->windowState() & ~Qt::WindowMaximized);
			});
		}
		if (state != Qt::WindowMinimized) {
			const auto is = (state == Qt::WindowMaximized)
				&& window()->testAttribute(Qt::WA_TranslucentBackground);
			if (_isMaximizedAndTranslucent != is) {
				_isMaximizedAndTranslucent = is;
				updateCornersRounding();
			}
			queueSizeConstraintsUpdate();
		}
	};
	Ui::Connect(
		window()->windowHandle(),
		&QWindow::windowStateChanged,
		handleStateChanged);

	ActivateDirectManipulation(window());

	window()->shownValue() | rpl::filter([=](bool shown) {
		return _handle && !shown;
	}) | rpl::on_next([=] {
		enableCloakingForHidden();
	}, window()->lifetime());
}

bool WindowHelper::filterNativeEvent(
		UINT msg,
		WPARAM wParam,
		LPARAM lParam,
		LRESULT *result) {
	Expects(_handle != nullptr);

	if (handleSystemButtonEvent(msg, wParam, lParam, result)) {
		return true;
	}

	switch (msg) {

	case WM_THEMECHANGED:
	case WM_DWMCOMPOSITIONCHANGED: {
		if (!::Platform::IsWindows8OrGreater()) {
			_roundedRegionSize = QSize();
			updateCornersRounding();
		}
	} return false;

	case WM_SYSCOMMAND: {
		// Win+Up / system menu arrive here before any state change,
		// so window may replace maximize / restore with its own behavior.
		const auto command = (wParam & 0xFFF0);
		if ((command != SC_MAXIMIZE && command != SC_RESTORE)
			|| IsIconic(_handle)) {
			return false;
		}
		auto request = SystemCommandRequest{
			.command = (command == SC_MAXIMIZE)
				? SystemCommand::Maximize
				: SystemCommand::Restore,
		};
		_systemCommandRequests.fire(&request);
		if (!request.handled) {
			return false;
		}
		if (result) *result = 0;
	} return true;

	case WM_ACTIVATE: {
		if (LOWORD(wParam) == WA_CLICKACTIVE) {
			Ui::MarkInactivePress(window(), true);
		}
		const auto active = (LOWORD(wParam) != WA_INACTIVE);
		if (_shadow) {
			if (active) {
				_shadow->update(WindowShadow::Change::Activate);
			} else {
				_shadow->update(WindowShadow::Change::Deactivate);
			}
		}
		updateWindowFrameColors(active);
		window()->update();
		_title->update();
	} return false;

	case WM_NCPAINT: {
		if (::Platform::IsWindows8OrGreater() || _title->isHidden()) {
			return false;
		}
		if (result) *result = 0;
	} return true;

	case WM_SETTEXT:
	case WM_SETICON: {
		if (::Platform::IsWindows8OrGreater() || _title->isHidden()) {
			return false;
		}
		// Classic caption painter reacts to these bypassing WM_NCPAINT,
		// so hide the window from it while DefWindowProc stores the value.
		const auto style = GetWindowLongPtr(_handle, GWL_STYLE);
		SetWindowLongPtr(_handle, GWL_STYLE, style & ~WS_VISIBLE);
		const auto res = DefWindowProc(_handle, msg, wParam, lParam);
		SetWindowLongPtr(_handle, GWL_STYLE, style);
		if (result) *result = res;
	} return true;

	case kWM_NCUAHDRAWCAPTION:
	case kWM_NCUAHDRAWFRAME: {
		if (::Platform::IsWindows8OrGreater() || _title->isHidden()) {
			return false;
		}
		if (result) *result = 0;
	} return true;

	case WM_NCCALCSIZE: {
		if (_title->isHidden() || !wParam) {
			return false;
		}
		const auto style = GetWindowLongPtr(_handle, GWL_STYLE);
		const auto fullscreen = (style & WS_POPUP)
			&& !(style & (WS_DLGFRAME | WS_THICKFRAME));
		if (fullscreen) {
			// Whole window is client, and Qt must not apply custom
			// margins of normal state (they stay set in full screen).
			if (result) {
				*result = 0;
			}
			return true;
		}
		const auto r = &((LPNCCALCSIZE_PARAMS)lParam)->rgrc[0];
		const auto maximized = [&] {
			WINDOWPLACEMENT wp;
			wp.length = sizeof(WINDOWPLACEMENT);
			return GetWindowPlacement(_handle, &wp)
				&& (wp.showCmd == SW_SHOWMAXIMIZED);
		}();
		const auto addBorders = maximized || nativeResize();
		if (addBorders) {
			const auto border = MaximizedBorder(_dpi.current());
			r->left += border.width();
			r->right -= border.width();
			if (maximized) {
				r->top += border.height();
			}
			r->bottom -= border.height();
		}
		if (maximized) {
			const auto hMonitor = MonitorFromWindow(
				_handle,
				MONITOR_DEFAULTTONEAREST);
			MONITORINFO mi;
			mi.cbSize = sizeof(mi);
			UINT uEdge = (UINT)-1;
			if (GetMonitorInfo(hMonitor, &mi)
				&& IsTaskbarAutoHidden(&mi.rcMonitor, &uEdge)) {
				switch (uEdge) {
				case ABE_LEFT: r->left += 1; break;
				case ABE_RIGHT: r->right -= 1; break;
				case ABE_TOP: r->top += 1; break;
				case ABE_BOTTOM: r->bottom -= 1; break;
				}
			}
		}
		if (result) *result = addBorders ? 0 : WVR_REDRAW;
	} return true;

	case WM_NCRBUTTONUP: {
		if (_title->isHidden()) {
			return false;
		}
		POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(_handle, &p);
		const auto mapped = QPoint(p.x, p.y)
			/ window()->windowHandle()->devicePixelRatio();
		ShowWindowMenu(window(), mapped);
		if (result) *result = 0;
	} return true;

	case WM_NCACTIVATE: {
		if (_title->isHidden()) {
			return false;
		}
		// DWM doesn't manage frames of layered windows, so themed caption
		// painter ignores lParam == -1 and flashes native caption for a frame.
		const auto layered = GetWindowLongPtr(_handle, GWL_EXSTYLE)
			& WS_EX_LAYERED;
		if (IsCompositionEnabled() && !layered) {
			const auto res = DefWindowProc(_handle, msg, wParam, -1);
			if (result) *result = res;
		} else {
			// Thanks https://github.com/melak47/BorderlessWindow
			if (result) *result = 1;
		}
	} return true;

	case WM_WINDOWPOSCHANGING:
	case WM_WINDOWPOSCHANGED: {
		auto placement = WINDOWPLACEMENT{
			.length = sizeof(WINDOWPLACEMENT),
		};
		if (!GetWindowPlacement(_handle, &placement)) {
			LOG(("System Error: GetWindowPlacement failed."));
			return false;
		}
		_title->refreshAdditionalPaddings(_handle, placement);
		if (_shadow) {
			if (placement.showCmd == SW_SHOWMAXIMIZED
				|| placement.showCmd == SW_SHOWMINIMIZED) {
				_shadow->update(WindowShadow::Change::Hidden);
			} else {
				_shadow->update(
					WindowShadow::Change::Moved | WindowShadow::Change::Resized,
					(WINDOWPOS*)lParam);
			}
		}
	} return false;

	case WM_SIZE: {
		if (wParam == SIZE_MAXIMIZED
			|| wParam == SIZE_RESTORED
			|| wParam == SIZE_MINIMIZED) {
			const auto now = window()->windowState();
			if (wParam != SIZE_RESTORED
				|| (now != Qt::WindowNoState
					&& now != Qt::WindowFullScreen)) {
				Qt::WindowState state = Qt::WindowNoState;
				if (wParam == SIZE_MAXIMIZED) {
					state = Qt::WindowMaximized;
				} else if (wParam == SIZE_MINIMIZED) {
					state = Qt::WindowMinimized;
				}
				window()->windowHandle()->windowStateChanged(state);
			}
			updateMargins();
			if (!::Platform::IsWindows8OrGreater()) {
				updateCornersRounding();
			}
			_title->refreshAdditionalPaddings(_handle);
			if (_shadow) {
				const auto changes = (wParam == SIZE_MINIMIZED
					|| wParam == SIZE_MAXIMIZED)
					? WindowShadow::Change::Hidden
					: (WindowShadow::Change::Resized
						| WindowShadow::Change::Shown);
				_shadow->update(changes);
			}
		}
	} return false;

	case WM_SHOWWINDOW: {
		if (_shadow) {
			const auto style = GetWindowLongPtr(_handle, GWL_STYLE);
			const auto changes = WindowShadow::Change::Resized
				| ((wParam && !(style & (WS_MAXIMIZE | WS_MINIMIZE)))
					? WindowShadow::Change::Shown
					: WindowShadow::Change::Hidden);
			_shadow->update(changes);
		}
	} return false;

	case WM_MOVE: {
		_title->refreshAdditionalPaddings(_handle);
		if (_shadow) {
			_shadow->update(WindowShadow::Change::Moved);
		}
	} return false;

	case WM_NCHITTEST: {
		if (!result || _title->isHidden()) {
			return false;
		}

		POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(_handle, &p);
		const auto ratio = window()->windowHandle()->devicePixelRatio();
		const auto mapped = QPoint(
			int(std::floor(p.x / ratio)),
			int(std::floor(p.y / ratio)));
		*result = [&]() -> LRESULT {
			if (!window()->rect().contains(mapped)) {
				return DefWindowProc(_handle, msg, wParam, lParam);
			}
			const auto maximized = window()->isMaximized()
				|| window()->isFullScreen();
			const auto px = int(std::ceil(
				st::windowTitleHeight
					* window()->windowHandle()->devicePixelRatio()
					/ 10.));
			if (nativeResize() && !maximized && (mapped.y() < px)) {
				return HTTOP;
			}
			auto request = HitTestRequest{
				.point = mapped,
			};
			_hitTestRequests.fire(&request);
			switch (const auto result = request.result) {
			case HitTestResult::Client:      return HTCLIENT;
			case HitTestResult::Caption:     return HTCAPTION;
			case HitTestResult::Top:         return HTTOP;
			case HitTestResult::TopRight:    return HTTOPRIGHT;
			case HitTestResult::Right:       return HTRIGHT;
			case HitTestResult::BottomRight: return HTBOTTOMRIGHT;
			case HitTestResult::Bottom:      return HTBOTTOM;
			case HitTestResult::BottomLeft:  return HTBOTTOMLEFT;
			case HitTestResult::Left:        return HTLEFT;
			case HitTestResult::TopLeft:     return HTTOPLEFT;

			case HitTestResult::Minimize:
			case HitTestResult::MaximizeRestore:
			case HitTestResult::Close: return systemButtonHitTest(result);

			case HitTestResult::None:
			default: return DefWindowProc(_handle, msg, wParam, lParam);
			};
		}();
		_systemButtonOver.fire(systemButtonHitTest(*result));
	} return true;

	case WM_DPICHANGED: {
		_dpi = LOWORD(wParam);
		InvokeQueued(_title, [=] {
			_title->refreshAdditionalPaddings(_handle);
		});
	} return false;

	}
	return false;
}

bool WindowHelper::fixedSize() const {
	return window()->minimumSize() == window()->maximumSize();
}

bool WindowHelper::handleSystemButtonEvent(
		UINT msg,
		WPARAM wParam,
		LPARAM lParam,
		LRESULT *result) {
	if (_title->isHidden()) {
		return false;
	}
	const auto testResult = LOWORD(wParam);
	const auto sysButtons = { HTMINBUTTON, HTMAXBUTTON, HTCLOSE };
	const auto overSysButton = ranges::contains(sysButtons, testResult);
	switch (msg) {
	case WM_NCLBUTTONDBLCLK:
	case WM_NCMBUTTONDBLCLK:
	case WM_NCRBUTTONDBLCLK:
	case WM_NCXBUTTONDBLCLK: {
		if (!overSysButton || fixedSize()) {
			return false;
		}
		// Ignore double clicks on system buttons.
		if (result) *result = 0;
	} return true;

	case WM_NCLBUTTONDOWN:
	case WM_NCLBUTTONUP:
		_systemButtonDown.fire((msg == WM_NCLBUTTONDOWN)
			? systemButtonHitTest(testResult)
			: HitTestResult::None);
		if (overSysButton) {
			if (result) *result = 0;
		}
		return overSysButton;
	case WM_NCMBUTTONDOWN:
	case WM_NCMBUTTONUP:
	case WM_NCRBUTTONDOWN:
	case WM_NCRBUTTONUP:
	case WM_NCXBUTTONDOWN:
	case WM_NCXBUTTONUP:
		if (!overSysButton) {
			return false;
		}
		if (result) *result = 0;
		return true;
	case WM_NCMOUSEHOVER:
	case WM_NCMOUSEMOVE:
		_systemButtonOver.fire(systemButtonHitTest(testResult));
		if (overSysButton) {
			if (result) *result = 0;
		}
		return overSysButton;
	case WM_NCMOUSELEAVE:
		_systemButtonOver.fire(HitTestResult::None);
		return false;
	}
	return false;
}

int WindowHelper::systemButtonHitTest(HitTestResult result) const {
	if (!SemiNativeSystemButtonProcessing()) {
		return HTCLIENT;
	}
	switch (result) {
	case HitTestResult::Minimize: return HTMINBUTTON;
	case HitTestResult::MaximizeRestore: return HTMAXBUTTON;
	case HitTestResult::Close: return HTCLOSE;
	}
	return HTTRANSPARENT;
}

HitTestResult WindowHelper::systemButtonHitTest(int result) const {
	if (!SemiNativeSystemButtonProcessing()) {
		return HitTestResult::None;
	}
	switch (result) {
	case HTMINBUTTON: return HitTestResult::Minimize;
	case HTMAXBUTTON: return HitTestResult::MaximizeRestore;
	case HTCLOSE: return HitTestResult::Close;
	}
	return HitTestResult::None;
}

int WindowHelper::titleHeight() const {
	return _title->isHidden() ? 0 : _title->height();
}

bool WindowHelper::nativeResize() const {
	Expects(window()->windowHandle() != nullptr);

	if (::Platform::IsWindows11OrGreater()) {
		switch (window()->windowHandle()->surfaceType()) {
		case QSurface::RasterSurface:
			return window()->windowHandle()->format().alphaBufferSize() <= 0;
		}

		return true;
	}

	return false;
}

void WindowHelper::updateWindowFrameColors() {
	updateWindowFrameColors(window()->isActiveWindow());
}

void WindowHelper::updateWindowFrameColors(bool active) {
	if (!_handle || !::Platform::IsWindows11OrGreater()) {
		return;
	}
	const auto bg = active
		? _title->st()->bgActive->c
		: _title->st()->bg->c;
	COLORREF bgRef = RGB(bg.red(), bg.green(), bg.blue());
	DwmSetWindowAttribute(
		_handle,
		kDWMWA_CAPTION_COLOR,
		&bgRef,
		sizeof(COLORREF));
	const auto fg = active
		? _title->st()->fgActive->c
		: _title->st()->fg->c;
	COLORREF fgRef = RGB(fg.red(), fg.green(), fg.blue());
	DwmSetWindowAttribute(
		_handle,
		kDWMWA_TEXT_COLOR,
		&fgRef,
		sizeof(COLORREF));
}

void WindowHelper::updateCloaking() {
	if (!_handle) {
		return;
	}
	const auto enabled = _cloakedForPlacement
		|| (window()->isHidden() && !_isFullScreen);
	const auto flag = BOOL(enabled ? TRUE : FALSE);
	DwmSetWindowAttribute(_handle, DWMWA_CLOAK, &flag, sizeof(flag));
}

void WindowHelper::enableCloakingForHidden() {
	Expects(_handle != nullptr);

	updateCloaking();

	const auto qwindow = window()->windowHandle();
	const auto firstExposeFilter = std::make_shared<QObject*>();
	const auto filter = [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Expose && qwindow->isExposed()) {
			InvokeQueued(qwindow, [=] {
				InvokeQueued(qwindow, [=] {
					updateCloaking();
				});
			});
			delete base::take(*firstExposeFilter);
		}
		return base::EventFilterResult::Continue;
	};
	*firstExposeFilter = base::install_event_filter(qwindow, filter);
}

std::optional<bool> WindowHelper::cloakForPlacement() {
	if (window()->isHidden() || _cloakedForPlacement) {
		return false;
	}
	auto cloaked = DWORD();
	if (DwmGetWindowAttribute(
			_handle,
			DWMWA_CLOAKED,
			&cloaked,
			sizeof(cloaked)) != S_OK) {
		return std::nullopt;
	} else if (cloaked & DWM_CLOAKED_APP) {
		return false;
	}
	const auto flag = BOOL(TRUE);
	if (DwmSetWindowAttribute(
			_handle,
			DWMWA_CLOAK,
			&flag,
			sizeof(flag)) != S_OK) {
		return std::nullopt;
	}
	return true;
}

void WindowHelper::updateMargins() {
	// Full screen keeps margins of normal state, each change makes Qt
	// resize frame and breaks geometry restored after full screen.
	if (!_handle || _updatingMargins || _isFullScreen) {
		return;
	}

	_updatingMargins = true;
	const auto guard = gsl::finally([&] { _updatingMargins = false; });

	RECT r{};
	const auto style = GetWindowLongPtr(_handle, GWL_STYLE);
	const auto styleEx = GetWindowLongPtr(_handle, GWL_EXSTYLE);
	const auto dpi = _dpi.current();
	if (AdjustWindowRectExForDpiSupported() && dpi) {
		AdjustWindowRectExForDpi(&r, style, false, styleEx, dpi);
	} else {
		AdjustWindowRectEx(&r, style, false, styleEx);
	}
	auto margins = nativeResize()
		? QMargins(0, r.top, 0, 0)
		: QMargins(r.left, r.top, -r.right, -r.bottom);
	_rcWorkDelta = QMargins();
	if (style & WS_MAXIMIZE) {
		RECT w, m;
		GetWindowRect(_handle , &w);
		m = w;

		HMONITOR hMonitor = MonitorFromRect(&w, MONITOR_DEFAULTTONEAREST);
		if (hMonitor) {
			MONITORINFO mi;
			mi.cbSize = sizeof(mi);
			GetMonitorInfo(hMonitor, &mi);
			m = mi.rcWork;
		}

		_rcWorkDelta = QMargins(
			w.left - m.left,
			w.top - m.top,
			m.right - w.right,
			m.bottom - w.bottom);

		// A moved or resized window stays maximized without filling the area.
		const auto border = MaximizedBorder(dpi);
		const auto fills = [](int delta, int border) {
			return (delta <= 0) && (delta >= -border);
		};
		const auto filling = (style & WS_MINIMIZE)
			|| (fills(_rcWorkDelta.left(), border.width())
				&& fills(_rcWorkDelta.top(), border.height())
				&& fills(_rcWorkDelta.right(), border.width())
				&& fills(_rcWorkDelta.bottom(), border.height()));
		if (!filling) {
			_rcWorkDelta = QMargins(
				-border.width(),
				-border.height(),
				-border.width(),
				-border.height());
		}

		_marginsDelta = _rcWorkDelta;

		// With native borders Qt already measures maximized frame itself,
		// shifting custom margins here made it 16px wider than client.
		if (!nativeResize()) {
			margins.setLeft(margins.left() - _rcWorkDelta.left());
			margins.setRight(margins.right() - _rcWorkDelta.right());
			margins.setBottom(margins.bottom() - _rcWorkDelta.bottom());
			margins.setTop(margins.top() - _rcWorkDelta.top());
		}
	} else if (!_isFullScreen && !_marginsDelta.isNull()) {
		if (!nativeResize()) {
			RECT w;
			GetWindowRect(_handle, &w);
			SetWindowPos(
				_handle,
				0,
				0,
				0,
				w.right - w.left - _marginsDelta.left() - _marginsDelta.right(),
				w.bottom - w.top - _marginsDelta.top() - _marginsDelta.bottom(),
				(SWP_NOMOVE
					| SWP_NOSENDCHANGING
					| SWP_NOZORDER
					| SWP_NOACTIVATE
					| SWP_NOREPOSITION));
		}
		_marginsDelta = QMargins();
	}

	if (_title->isHidden()) {
		margins = QMargins();
		_marginsDelta = QMargins();
	}
	SetCustomMargins(window()->windowHandle(), margins);
}

void WindowHelper::fixMaximizedWindow() {
	if (!_handle) {
		return;
	}
	const auto style = GetWindowLongPtr(_handle, GWL_STYLE);
	if (style & WS_MAXIMIZE) {
		auto w = RECT();
		GetWindowRect(_handle, &w);
		if (const auto hMonitor = MonitorFromRect(&w, MONITOR_DEFAULTTONEAREST)) {
			MONITORINFO mi;
			mi.cbSize = sizeof(mi);
			GetMonitorInfo(hMonitor, &mi);
			const auto m = mi.rcWork;
			SetWindowPos(
				_handle,
				0,
				0,
				0,
				m.right - m.left - _rcWorkDelta.left() - _rcWorkDelta.right(),
				m.bottom - m.top - _rcWorkDelta.top() - _rcWorkDelta.bottom(),
				SWP_NOMOVE | SWP_NOSENDCHANGING | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREPOSITION);
		}
	}
}

void WindowHelper::updateSizeConstraints() {
	const auto title = titleHeight();
	if (_minimumBodyHeight) {
		window()->setMinimumHeight(title + *_minimumBodyHeight);
	}
	if (_maximumBodyHeight) {
		window()->setMaximumHeight(title + *_maximumBodyHeight);
	}
}

QRect WindowHelper::moveNativeWindow(QRect rect) {
	const auto qwindow = window()->windowHandle();
	const auto dpi = [&] {
		return GetDpiForWindowSupported()
			? GetDpiForWindow(_handle)
			: _dpi.current();
	};
	const auto constrained = [&](QRect geometry) {
		const auto limited = geometry.size().boundedTo(window()->maximumSize());
		const auto size = limited.expandedTo(window()->minimumSize());
		return QRect(geometry.topLeft(), size);
	};
	auto fallback = std::optional<QRect>();
	const auto request = [&] {
		const auto body = fallback.value_or(rect);
		return constrained(body.marginsAdded({ 0, titleHeight(), 0, 0 }));
	};
	updateSizeConstraints();
	auto visited = base::flat_set<uint>{ dpi() };
	// A move that changes the DPI keeps the old margins, so move again.
	for (auto i = 0; i != kMaxGeometryDeliveries; ++i) {
		const auto was = dpi();
		const auto delivered = request();
		qwindow->setGeometry(delivered);
		updateSizeConstraints();
		const auto now = dpi();
		const auto actual = qwindow->geometry();
		const auto left = kMaxGeometryDeliveries - i - (fallback ? 1 : 2);
		if (now == was && actual == request()) {
			break;
		} else if (left > 0
			&& (now == was
				? (delivered != request())
				: visited.emplace(now).second)) {
			continue;
		} else if (actual == constrained(actual)) {
			break;
		} else if (!fallback) {
			fallback = constrained(actual).marginsRemoved(
				{ 0, titleHeight(), 0, 0 });
		}
	}
	return qwindow->geometry();
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
bool WindowHelper::nativeMoveExclusive(QRect rect) const {
	const auto qwindow = window()->windowHandle();
	const auto current = qwindow->screen();
	auto frame = RECT();
	if (!current
		|| !_marginsDelta.isNull()
		|| window()->hasHeightForWidth()
		|| window()->minimumSize().isEmpty()
		|| rect.height() > QWIDGETSIZE_MAX
		|| !AdjustWindowRectExForDpiSupported()
		|| !GetDpiForWindowSupported()
		|| !GetWindowRect(_handle, &frame)) {
		return false;
	}
	const auto visible = !window()->isHidden();
	const auto size = window()->size();
	if (visible) {
		const auto title = titleHeight();
		auto lower = window()->minimumSize();
		auto upper = window()->maximumSize();
		if (_minimumBodyHeight
			&& lower.height() != title + *_minimumBodyHeight) {
			lower.setHeight(title + *_minimumBodyHeight);
			if (size.expandedTo(lower) != size) {
				return false;
			}
		}
		if (_maximumBodyHeight
			&& upper.height() != title + *_maximumBodyHeight) {
			upper.setHeight(title + *_maximumBodyHeight);
			const auto bounded = size.boundedTo(upper);
			if (bounded != size && bounded.expandedTo(lower) != size) {
				return false;
			}
		}
	}
	const auto client = qwindow->handle()->geometry();
	const auto measured = QMargins(
		client.x() - frame.left,
		client.y() - frame.top,
		frame.right - client.x() - client.width(),
		frame.bottom - client.y() - client.height());
	if (measured.left() < 0 || measured.top() < 0) {
		return false;
	}
	const auto screens = current->virtualSiblings();
	auto dpis = base::flat_set<uint>{
		GetDpiForWindow(_handle),
		_dpi.current(),
	};
	for (const auto sibling : screens) {
		if (sibling->devicePixelRatio() < 1.) {
			return false;
		}
		dpis.emplace(uint(qRound(sibling->handle()->logicalDpi().first)));
	}
	const auto shown = !_title->isHidden();
	const auto custom = [&](QMargins system) {
		return !shown
			? QMargins()
			: nativeResize()
			? QMargins(0, -system.top(), 0, 0)
			: -system;
	};
	const auto sum = [](QMargins margins) {
		return QSize(
			margins.left() + margins.right(),
			margins.top() + margins.bottom());
	};
	const auto style = GetWindowLongPtr(_handle, GWL_STYLE);
	const auto styleEx = GetWindowLongPtr(_handle, GWL_EXSTYLE);
	auto systems = std::vector<QMargins>();
	auto padding = 0;
	for (const auto dpi : dpis) {
		auto r = RECT();
		if (!dpi || !AdjustWindowRectExForDpi(&r, style, false, styleEx, dpi)) {
			return false;
		}
		systems.emplace_back(-r.left, -r.top, r.right, r.bottom);
		padding = std::max(padding, int(dpi / USER_DEFAULT_SCREEN_DPI) + 1);
	}
	auto leading = QSize(measured.left(), measured.top());
	auto nearest = leading;
	auto trailing = QSize(measured.right(), measured.bottom());
	auto most = sum(measured);
	auto least = most;
	for (const auto &system : systems) {
		const auto full = system + custom(system);
		const auto start = QSize(full.left(), full.top());
		leading = leading.expandedTo(start);
		nearest = nearest.boundedTo(start);
		trailing = trailing.expandedTo(QSize(full.right(), full.bottom()));
		for (const auto &other : systems) {
			const auto mixed = sum(system + custom(other));
			most = most.expandedTo(mixed);
			least = least.boundedTo(mixed);
		}
	}
	const auto low = shown ? _title->st()->height : 0;
	const auto high = (shown && CheckTitlePaddingRequired())
		? std::max(titleHeight(), low + padding)
		: titleHeight();
	const auto maximum = [&](int title) {
		return QSize(
			window()->maximumWidth(),
			(_maximumBodyHeight
				? (title + *_maximumBodyHeight)
				: window()->maximumHeight()));
	};
	const auto minimum = [&](int title) {
		return QSize(
			window()->minimumWidth(),
			(_minimumBodyHeight
				? (title + *_minimumBodyHeight)
				: window()->minimumHeight()));
	};
	const auto request = [&](int title) {
		return QSize(rect.width(), rect.height() + title)
			.boundedTo(maximum(title))
			.expandedTo(minimum(title));
	};
	const auto lowest = request(low);
	const auto largest = request(high);
	const auto center = [](int64 edge, int length) {
		return (edge * 2 + length - 1) / 2;
	};
	const auto centerX = center(rect.x(), largest.width());
	const auto centerTop = center(int64(rect.y()) - high, lowest.height());
	const auto centerBottom = center(int64(rect.y()) - low, largest.height());
	auto screen = (QScreen*)nullptr;
	for (const auto sibling : screens) {
		const auto area = sibling->geometry();
		if (centerX < area.left()
			|| centerX > area.right()
			|| centerBottom < area.top()
			|| centerTop > area.bottom()) {
			continue;
		} else if (screen
			|| centerTop < area.top()
			|| centerBottom > area.bottom()) {
			return false;
		}
		screen = sibling;
	}
	if (!screen) {
		return false;
	}
	const auto corner = [&](int title) {
		return QHighDpi::toNativeGlobalPosition(
			QPoint(rect.x(), rect.y() - title),
			screen);
	};
	const auto resizes = visible && (high > low);
	const auto slack = resizes
		? (int(std::ceil(screen->devicePixelRatio())) - 1)
		: 0;
	const auto extra = resizes
		? (most + most - least + QSize(slack * 2, slack * 2))
		: (trailing + most - least);
	auto target = QHighDpi::toNativePixels(largest, screen)
		.expandedTo(QHighDpi::toNativePixels(minimum(high), current));
	auto shortest = QHighDpi::toNativePixels(lowest, screen)
		.boundedTo(QHighDpi::toNativePixels(lowest, current));
	if (resizes) {
		shortest = shortest.boundedTo(
			QHighDpi::toNativePixels(minimum(low), screen));
		if ((_minimumBodyHeight && size.expandedTo(minimum(high)) != size)
			|| (_maximumBodyHeight
				&& size.boundedTo(maximum(low)) != size)) {
			target = target.expandedTo(
				QHighDpi::toNativePixels(size, screen));
		}
	}
	const auto sizes = target + extra;
	const auto reach = shortest + least;
	const auto from = corner(high)
		- QPoint(leading.width() + slack, leading.height() + slack);
	const auto till = corner(low) + QPoint(sizes.width(), sizes.height());
	const auto last = corner(low)
		+ QPoint(slack - nearest.width(), slack - nearest.height());
	const auto monitor = screen->handle()->geometry();
	if (reach.isEmpty()
		|| last.x() > monitor.right()
		|| last.y() > monitor.bottom()
		|| from.x() + reach.width() <= monitor.left()
		|| from.y() + reach.height() <= monitor.top()) {
		return false;
	}
	const auto envelope = QRect(from, till - QPoint(1, 1));
	for (const auto sibling : screens) {
		if (sibling != screen
			&& sibling->handle()->geometry().intersects(envelope)) {
			return false;
		}
	}
	return true;
}
#endif // Qt >= 6.0.0

HWND GetCurrentHandle(not_null<QWidget*> widget) {
	const auto toplevel = widget->window();
	const auto window = toplevel->windowHandle();
	return window ? GetCurrentHandle(window) : nullptr;
}

HWND GetCurrentHandle(not_null<QWindow*> window) {
	return reinterpret_cast<HWND>(window->winId());
}

std::unique_ptr<BasicWindowHelper> CreateSpecialWindowHelper(
		not_null<RpWidget*> window) {
	return std::make_unique<WindowHelper>(window);
}

bool NativeWindowFrameSupported() {
	return true;
}

rpl::producer<FullScreenEvent> FullScreenEvents(
		not_null<RpWidget*> window) {
	return rpl::never<FullScreenEvent>();
}

} // namespace Ui::Platform
