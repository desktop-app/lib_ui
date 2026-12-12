// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/gl/gl_detection.h"

#include "ui/gl/gl_shader.h"
#include "ui/integration.h"
#include "base/debug_log.h"
#include "base/event_filter.h"
#include "base/options.h"
#include "base/platform/base_platform_info.h"

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
#include "base/platform/linux/base_linux_library.h"
#endif // !Q_OS_MACOS && !Q_OS_WIN

#include <QtCore/QSet>
#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtCore/QLibraryInfo>
#include <QtGui/QWindow>
#include <QtGui/QOpenGLContext>
#include <QtGui/QOpenGLFunctions>
#include <QOpenGLWidget>
#include <crl/crl_on_main.h>

#ifdef DESKTOP_APP_USE_ANGLE
#include <QtGui/QGuiApplication>
#include <qpa/qplatformnativeinterface.h>
#include <EGL/egl.h>
#endif // DESKTOP_APP_USE_ANGLE

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
#include <rhi/qrhi.h>
#include <qpa/qplatformbackingstore.h>
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
#include <QtGui/QOffscreenSurface>
#include <QtGui/QSurfaceFormat>
#if QT_CONFIG(vulkan)
#include <QtGui/QVulkanInstance>
#endif // QT_CONFIG(vulkan)
#endif // !Q_OS_MACOS && !Q_OS_WIN
#endif // Qt >= 6.7 && !DESKTOP_APP_DISABLE_PRIVATE_QT_API

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
extern "C" {
void _libOpenGL_so_tramp_resolve_all(void) __attribute__((weak));
void _libEGL_so_tramp_resolve_all(void) __attribute__((weak));
void _libGLX_so_tramp_resolve_all(void) __attribute__((weak));
} // extern "C"
#endif // !Q_OS_MACOS && !Q_OS_WIN

#define LOG_ONCE(x) [[maybe_unused]] static auto logged = [&] { LOG(x); return true; }();

namespace Ui::GL {
namespace {

bool ForceDisabled/* = false*/;
bool LastCheckCrashed/* = false*/;

enum class CrashCheckStage {
	OpenGL,
	Vulkan,
};

base::options::toggle OptionUseQtRhi({
	.id = kOptionUseQtRhi,
	.name = "Use Qt RHI renderer",
	.description = "Render the main window on the GPU instead of the CPU.",
	.defaultValue = true,
	.scope = [] {
#ifndef DESKTOP_APP_DISABLE_PRIVATE_QT_API
		return QLibraryInfo::version() >= QVersionNumber(6, 7);
#else // !DESKTOP_APP_DISABLE_PRIVATE_QT_API
		return false;
#endif // DESKTOP_APP_DISABLE_PRIVATE_QT_API
	},
	.restartRequired = true,
});

base::options::toggle OptionForceANGLE({
	.id = kOptionForceANGLE,
	.name = "Force ANGLE renderer",
	.description = "Use ANGLE for accelerated media and calls. "
		"Render the main window on the CPU.",
	.defaultValue = false,
	.scope = [] {
#if defined DESKTOP_APP_USE_ANGLE && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		return true;
#else
		return false;
#endif
	},
	.restartRequired = true,
});

[[nodiscard]] bool VulkanRhiAvailable() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && QT_CONFIG(vulkan) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	return Platform::IsWayland()
		&& QLibraryInfo::version() >= QVersionNumber(6, 7);
#else
	return false;
#endif
}

base::options::toggle OptionEnableVulkanRhi({
	.id = kOptionEnableVulkanRhi,
	.name = "Enable Vulkan renderer",
	.description = "Use Vulkan for GPU rendering "
		"instead of OpenGL when it is available.",
	.defaultValue = true,
	.scope = [] { return VulkanRhiAvailable(); },
	.restartRequired = true,
});

#ifdef DESKTOP_APP_USE_ANGLE
ANGLE ResolvedANGLE/* = ANGLE::Auto*/;

QList<QByteArray> EGLExtensions(not_null<QOpenGLContext*> context) {
	const auto native = QGuiApplication::platformNativeInterface();
	Assert(native != nullptr);

	const auto display = static_cast<EGLDisplay>(
		native->nativeResourceForContext(
			QByteArrayLiteral("egldisplay"),
			context));
	return display
		? QByteArray(eglQueryString(display, EGL_EXTENSIONS)).split(' ')
		: QList<QByteArray>();
}
#endif // DESKTOP_APP_USE_ANGLE

[[nodiscard]] QByteArray CrashCheckMarker(CrashCheckStage stage) {
	return (stage == CrashCheckStage::Vulkan) ? "vulkan" : "1";
}

void CrashCheckStart(CrashCheckStage stage) {
	auto f = QFile(Integration::Instance().openglCheckFilePath());
	if (f.open(QIODevice::WriteOnly)) {
		f.write(CrashCheckMarker(stage));
		f.close();
	}
}

[[nodiscard]] bool OpenGLLibraryAvailable() {
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
	static const auto available = [] {
		const auto check = [](void (*tramp)(), const char *name) {
			return !tramp
				|| (base::Platform::LoadLibrary(name, RTLD_NODELETE)
					!= nullptr);
		};
		if (!check(_libOpenGL_so_tramp_resolve_all, "libOpenGL.so.0")) {
			return false;
		} else if (Platform::IsWayland()) {
			return check(_libEGL_so_tramp_resolve_all, "libEGL.so.1");
		} else if (Platform::IsX11()) {
			return check(_libGLX_so_tramp_resolve_all, "libGLX.so.0");
		}
		return true;
	}();
	return available;
#else // !Q_OS_MACOS && !Q_OS_WIN
	return true;
#endif // Q_OS_MACOS || Q_OS_WIN
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN) && QT_CONFIG(vulkan)
// Before 545 NVIDIA presents Vulkan via egl-wayland, crashing on first frame.
constexpr auto kNvidiaNativeWaylandWsiSince = 545;

[[nodiscard]] int NvidiaDriverMajor(
		const VkPhysicalDeviceDriverProperties &driver,
		uint32 packedVersion) {
	auto major = 0;
	for (const auto ch : driver.driverInfo) {
		if (ch < '0' || ch > '9') {
			break;
		}
		major = major * 10 + (ch - '0');
	}
	return major ? major : int(packedVersion >> 22);
}

[[nodiscard]] bool VulkanPresentsThroughEglWayland(
		QVulkanInstance &instance,
		VkPhysicalDevice device) {
	const auto getProperties2 = reinterpret_cast<
		PFN_vkGetPhysicalDeviceProperties2>(
			instance.getInstanceProcAddr("vkGetPhysicalDeviceProperties2"));
	if (!getProperties2) {
		return false;
	}
	auto driver = VkPhysicalDeviceDriverProperties{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
	};
	auto properties = VkPhysicalDeviceProperties2{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
		.pNext = &driver,
	};
	getProperties2(device, &properties);
	LOG(("RHI: Vulkan driver %1 %2."
		).arg(QString::fromUtf8(driver.driverName)
		).arg(QString::fromUtf8(driver.driverInfo)));
	return Platform::IsWayland()
		&& (driver.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY)
		&& (NvidiaDriverMajor(driver, properties.properties.driverVersion)
			< kNvidiaNativeWaylandWsiSince);
}

[[nodiscard]] std::optional<RhiCapabilities> ProbeVulkanCapabilities(
		QRhi::Flags flags) {
	auto instance = QVulkanInstance();
	if (instance.supportedApiVersion() >= QVersionNumber(1, 1)) {
		instance.setApiVersion(QVersionNumber(1, 1));
	}
	if (!instance.create()) {
		LOG(("RHI: Vulkan instance not available."));
		return std::nullopt;
	}
	auto params = QRhiVulkanInitParams();
	params.inst = &instance;
	const auto rhi = std::unique_ptr<QRhi>(
		QRhi::create(QRhi::Vulkan, &params, flags));
	if (!rhi) {
		LOG(("RHI: Vulkan probe failed, no device."));
		return std::nullopt;
	}
	const auto info = rhi->driverInfo();
	const auto software = (info.deviceType == QRhiDriverInfo::CpuDevice);
	const auto compute = rhi->isFeatureSupported(QRhi::Compute);
	LOG(("RHI: Vulkan probe device=%1 software=%2 compute=%3."
		).arg(QString::fromUtf8(info.deviceName)
		).arg(software ? "yes" : "no"
		).arg(compute ? "yes" : "no"));
	if (software) {
		LOG(("RHI: Vulkan not chosen, software device."));
		return std::nullopt;
	}
	const auto native = static_cast<const QRhiVulkanNativeHandles*>(
		rhi->nativeHandles());
	if (native && VulkanPresentsThroughEglWayland(instance, native->physDev)) {
		LOG(("RHI: Vulkan not chosen, driver presents through egl-wayland."));
		return std::nullopt;
	}
	return RhiCapabilities{
		.supported = true,
		.compute = compute,
		.vulkan = true,
	};
}
#endif // !Q_OS_MACOS && !Q_OS_WIN && QT_CONFIG(vulkan)

[[nodiscard]] RhiCapabilities ProbeRhiCapabilities() {
	const auto flags = qEnvironmentVariableIntValue(
		"QSG_RHI_PREFER_SOFTWARE_RENDERER")
		? QRhi::Flags(QRhi::PreferSoftwareRenderer)
		: QRhi::Flags();
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
	auto offscreen = std::unique_ptr<QOffscreenSurface>();
#endif // !Q_OS_MACOS && !Q_OS_WIN
	auto rhi = std::unique_ptr<QRhi>();
#ifdef Q_OS_MACOS
	if (Platform::MetalSupported()) {
		auto params = QRhiMetalInitParams();
		rhi.reset(QRhi::create(QRhi::Metal, &params, flags));
	}
#elif defined(Q_OS_WIN) // Q_OS_MACOS
	auto params = QRhiD3D11InitParams();
	rhi.reset(QRhi::create(QRhi::D3D11, &params, flags));
#else // Q_OS_MACOS || Q_OS_WIN
#if QT_CONFIG(vulkan)
	if (OptionEnableVulkanRhi.relevant() && OptionEnableVulkanRhi.value()) {
		CrashCheckStart(CrashCheckStage::Vulkan);
		if (const auto vulkan = ProbeVulkanCapabilities(flags)) {
			return *vulkan;
		}
		LOG(("RHI: Falling back to OpenGL."));
		CrashCheckStart(CrashCheckStage::OpenGL);
	}
#endif // QT_CONFIG(vulkan)
	if (!OpenGLLibraryAvailable()) {
		LOG(("RHI: OpenGL library unavailable."));
		return {};
	}
	const auto tryCreate = [&](QSurfaceFormat format) {
		offscreen.reset(QRhiGles2InitParams::newFallbackSurface(format));
		if (!offscreen) {
			return;
		}
		auto params = QRhiGles2InitParams();
		params.format = format;
		params.fallbackSurface = offscreen.get();
		rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, flags));
	};
	// Compute needs a 4.3 core context, plain 3D rendering does not. Probe
	// the richer format first to detect compute, then fall back so a
	// render-only GPU still counts as supported.
	auto format = QSurfaceFormat::defaultFormat();
	format.setVersion(4, 3);
	format.setProfile(QSurfaceFormat::CoreProfile);
	tryCreate(format);
	if (!rhi) {
		tryCreate(QSurfaceFormat::defaultFormat());
	}
#endif // Q_OS_MACOS || Q_OS_WIN
	if (!rhi) {
		LOG(("RHI: Probe failed, no device."));
		return {};
	}
	const auto info = rhi->driverInfo();
	// Qt reports no device type on OpenGL, Mesa names its CPU rasterizers.
	const auto software = (info.deviceType == QRhiDriverInfo::CpuDevice)
		|| info.deviceName.contains("llvmpipe")
		|| info.deviceName.contains("softpipe");
	const auto compute = rhi->isFeatureSupported(QRhi::Compute);
	LOG(("RHI: Probe backend=%1 device=%2 software=%3 compute=%4."
		).arg(rhi->backendName()
		).arg(info.deviceName
		).arg(software ? "yes" : "no"
		).arg(compute ? "yes" : "no"));
	if (software) {
		LOG(("RHI: Not supported, software device."));
		return {};
	}
	return {
		.supported = true,
		.compute = compute,
	};
}
#endif // Qt >= 6.7 && !DESKTOP_APP_DISABLE_PRIVATE_QT_API

} // namespace

const char kOptionUseQtRhi[] = "use-qt-rhi";
const char kOptionForceANGLE[] = "force-angle";
const char kOptionEnableVulkanRhi[] = "enable-vulkan-rhi";

Capabilities CheckCapabilities(QWidget *widget) {
	if (WidgetsRhiSupported()) {
		return {};
	}
	if (!Platform::IsMac()) {
		if (ForceDisabled) {
			LOG_ONCE(("OpenGL: Force-disabled."));
			return {};
		} else if (LastCheckCrashed) {
			LOG_ONCE(("OpenGL: Last-crashed."));
			return {};
		} else if (!OpenGLLibraryAvailable()) {
			LOG_ONCE(("OpenGL: Library not available."));
			return {};
		}
	}

	[[maybe_unused]] static const auto BugListInited = [] {
		if (!QFile::exists(":/misc/gpu_driver_bug_list.json")) {
			return false;
		}
		LOG(("OpenGL: Using custom 'gpu_driver_bug_list.json'."));
		qputenv("QT_OPENGL_BUGLIST", ":/misc/gpu_driver_bug_list.json");
		return true;
	}();

	// The probe is expensive and creates a transient native window, so
	// remember the result of the parentless run: the capabilities are
	// facts about the GPU and don't change while the app is running.
	static auto CachedTopLevel = std::optional<Capabilities>();
	if (!widget && CachedTopLevel) {
		return *CachedTopLevel;
	}

	CrashCheckStart(CrashCheckStage::OpenGL);
	const auto guard = gsl::finally([=] {
		CrashCheckFinish();
	});

	auto tester = QOpenGLWidget(widget);
	if (!widget) {
		// Recent Windows 11 builds sometimes keep compositing the last
		// visual of a destroyed window that carried a swapchain, leaving
		// an unclickable ghost of it on screen until DWM restarts (the
		// same OS bug shows a white box for a hidden Chrome helper
		// window). Shape the probe window like Qt shapes the fallback
		// window of QOffscreenSurface - frameless, 1x1 and nudged just
		// outside the desktop corner instead of a default-sized
		// captioned window - so the worst such leftover is a single
		// pixel off screen, not a white rectangle.
		tester.setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
		tester.move(-1, -1);
		tester.resize(1, 1);
	}
	tester.setAttribute(Qt::WA_TranslucentBackground);
	if (tester.window()->testAttribute(Qt::WA_TranslucentBackground)) {
		auto format = tester.format();
		format.setAlphaBufferSize(8);
		tester.setFormat(format);
	}
	const auto guard2 = [&]() -> std::optional<gsl::final_action<Fn<void()>>> {
		if (!tester.window()->windowHandle()) {
			tester.window()->createWinId();
			return gsl::finally(Fn<void()>([&] {
				tester.window()->windowHandle()->destroy();
				tester.window()->setAttribute(Qt::WA_OutsideWSRange, false);
			}));
		}
		return std::nullopt;
	}();
	tester.grabFramebuffer(); // Force initialize().

	const auto context = tester.context();
	if (!context
		|| !context->isValid()
		|| !context->makeCurrent(tester.window()->windowHandle())) {
		LOG_ONCE(("OpenGL: Could not create widget in a window."));
		return {};
	}
	const auto functions = context->functions();
	using Feature = QOpenGLFunctions;
	if (!functions->hasOpenGLFeature(Feature::NPOTTextures)) {
		LOG_ONCE(("OpenGL: NPOT textures not supported."));
		return {};
	} else if (!functions->hasOpenGLFeature(Feature::Framebuffers)) {
		LOG_ONCE(("OpenGL: Framebuffers not supported."));
		return {};
	} else if (!functions->hasOpenGLFeature(Feature::Shaders)) {
		LOG_ONCE(("OpenGL: Shaders not supported."));
		return {};
	}
	{
		auto program = QOpenGLShaderProgram();
		LinkProgram(
			&program,
			VertexShader({
				VertexViewportTransform(),
				VertexPassTextureCoord(),
			}),
			FragmentShader({
				FragmentSampleARGB32Texture(),
			}));
		if (!program.isLinked()) {
			LOG_ONCE(("OpenGL: Could not link simple shader."));
			return {};
		}
	}

	const auto supported = context->format();
	switch (supported.profile()) {
	case QSurfaceFormat::NoProfile: {
		if (supported.renderableType() == QSurfaceFormat::OpenGLES) {
			LOG_ONCE(("OpenGL Profile: OpenGLES."));
		} else {
			LOG_ONCE(("OpenGL Profile: NoProfile."));
		}
	} break;
	case QSurfaceFormat::CoreProfile: {
		LOG_ONCE(("OpenGL Profile: Core."));
	} break;
	case QSurfaceFormat::CompatibilityProfile: {
		LOG_ONCE(("OpenGL Profile: Compatibility."));
	} break;
	}

	static const auto checkVendor = [&] {
		const auto renderer = reinterpret_cast<const char*>(
			functions->glGetString(GL_RENDERER));
		LOG(("OpenGL Renderer: %1").arg(renderer ? renderer : "[nullptr]"));
		const auto vendor = reinterpret_cast<const char*>(
			functions->glGetString(GL_VENDOR));
		LOG(("OpenGL Vendor: %1").arg(vendor ? vendor : "[nullptr]"));
		const auto version = reinterpret_cast<const char*>(
			functions->glGetString(GL_VERSION));
		LOG(("OpenGL Version: %1").arg(version ? version : "[nullptr]"));
		const auto extensions = context->extensions();
		auto list = QStringList();
		for (const auto &extension : extensions) {
			list.append(QString::fromLatin1(extension));
		}
		LOG(("OpenGL Extensions: %1").arg(list.join(", ")));

#ifdef DESKTOP_APP_USE_ANGLE
		// A desktop GL context has no EGL display, asking for one only
		// makes the platform plugin complain about an invalid key.
		if (context->isOpenGLES()) {
			auto egllist = QStringList();
			for (const auto &extension : EGLExtensions(context)) {
				egllist.append(QString::fromLatin1(extension));
			}
			LOG(("EGL Extensions: %1").arg(egllist.join(", ")));
		}
#endif // DESKTOP_APP_USE_ANGLE

		return true;
	}();
	if (!checkVendor) {
		return {};
	}

	const auto version = u"%1.%2"_q
		.arg(supported.majorVersion())
		.arg(supported.majorVersion());
	auto result = Capabilities{ .supported = true };
	if (supported.alphaBufferSize() >= 8) {
		result.transparency = true;
		LOG_ONCE(("OpenGL: QOpenGLContext created, version: %1."
			).arg(version));
	} else {
		LOG_ONCE(("OpenGL: QOpenGLContext without alpha created, version: %1"
			).arg(version));
	}
	if (!widget) {
		CachedTopLevel = result;
	}
	return result;
}

Backend ChooseBackendDefault(Capabilities capabilities) {
	if (WidgetsRhiSupported()) {
		return Backend::QRhi;
	}
	const auto use = ::Platform::IsMac()
		? true
		: ::Platform::IsWindows()
		? capabilities.supported
		: capabilities.transparency;
	return use ? Backend::OpenGL : Backend::Raster;
}

bool WidgetsRhiEnabled() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	if (!OptionUseQtRhi.value()
		|| (OptionForceANGLE.relevant() && OptionForceANGLE.value())) {
		return false;
	} else if (!Platform::IsMac()) {
		if (ForceDisabled || LastCrashCheckFailed()) {
			return false;
		}
	}
	return true;
#else
	return false;
#endif
}

bool WidgetsRhiSupported() {
	return WidgetsRhiEnabled() && CheckRhiCapabilities().supported;
}

bool WidgetsRhiVulkan() {
	return WidgetsRhiSupported() && CheckRhiCapabilities().vulkan;
}

RhiCapabilities CheckRhiCapabilities() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	static const auto result = [] {
		if (!Platform::IsMac()) {
			if (ForceDisabled || LastCrashCheckFailed()) {
				return RhiCapabilities();
			}
			CrashCheckStart(CrashCheckStage::OpenGL);
		}
		const auto value = ProbeRhiCapabilities();
		if (!Platform::IsMac()) {
			CrashCheckFinish();
		}
		return value;
	}();
	return result;
#else
	return {};
#endif
}

void DetectLastCheckCrash() {
	[[maybe_unused]] static const auto Once = [] {
		const auto path = Integration::Instance().openglCheckFilePath();
		if (Platform::IsMac() || !QFile::exists(path)) {
			return false;
		}
		auto f = QFile(path);
		const auto marker = f.open(QIODevice::ReadOnly)
			? f.readAll()
			: QByteArray();
		f.close();
		if (marker != CrashCheckMarker(CrashCheckStage::Vulkan)) {
			LastCheckCrashed = true;
			return false;
		}
		LOG(("RHI: Last check crashed with Vulkan, disabling it."));
		OptionEnableVulkanRhi.set(false);
		CrashCheckFinish();
		return false;
	}();
}

bool LastCrashCheckFailed() {
	DetectLastCheckCrash();
	return LastCheckCrashed;
}

void CrashCheckFinish() {
	QFile::remove(Integration::Instance().openglCheckFilePath());
}

void CrashCheckFirstFrame(not_null<QWidget*> window) {
	if (Platform::IsMac()) {
		return;
	}
#ifdef QT_RHI_DRIVER_CALL_GUARD
	// WHY: only Qt and the GPU driver run inside the guarded calls,
	// so a crash in our own rendering never disables RHI.
	qt_set_rhi_driver_call_guard([](bool begin) {
		if (begin) {
			CrashCheckStart(WidgetsRhiVulkan()
				? CrashCheckStage::Vulkan
				: CrashCheckStage::OpenGL);
		} else {
			CrashCheckFinish();
		}
	});
#else // QT_RHI_DRIVER_CALL_GUARD
	struct State {
		QPointer<QWindow> handle;
		bool armed = false;
	};
	const auto state = std::make_shared<State>();
	const auto guard = [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Expose
			&& state->armed
			&& state->handle
			&& state->handle->isExposed()) {
			state->armed = false;
			CrashCheckStart(WidgetsRhiVulkan()
				? CrashCheckStage::Vulkan
				: CrashCheckStage::OpenGL);
			crl::on_main([] { CrashCheckFinish(); });
		}
		return base::EventFilterResult::Continue;
	};
	const auto attach = [=] {
		const auto handle = window->windowHandle();
		if (!handle) {
			return;
		}
		state->armed = true;
		if (state->handle.data() != handle) {
			state->handle = handle;
			base::install_event_filter(handle, guard);
		}
	};
	base::install_event_filter(window, [=](not_null<QEvent*> e) {
		if (e->type() == QEvent::WinIdChange) {
			attach();
		}
		return base::EventFilterResult::Continue;
	});
	attach();
#endif // QT_RHI_DRIVER_CALL_GUARD
}

void ForceDisable(bool disable) {
	if (!Platform::IsMac()) {
		ForceDisabled = disable;
	}
}

#ifdef DESKTOP_APP_USE_ANGLE
void ConfigureANGLE() {
	qunsetenv("DESKTOP_APP_QT_ANGLE_PLATFORM");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	// Restarted instance inherits variables set below, marker tells them apart
	// from user ones, which are left alone together with backend file choice.
	if (qEnvironmentVariableIntValue("DESKTOP_APP_QT_OPENGL_DEFAULT")) {
		qunsetenv("QT_OPENGL");
		qunsetenv("QT_ANGLE_PLATFORM");
	}
	if (OptionForceANGLE.value()) {
		qputenv("QT_OPENGL", "angle");
		LOG(("ANGLE: Forced by experimental option, RHI disabled."));
		if (!qEnvironmentVariableIsEmpty("QT_ANGLE_PLATFORM")) {
			return;
		}
	} else if (!qEnvironmentVariableIsEmpty("QT_OPENGL")
		|| !qEnvironmentVariableIsEmpty("QT_ANGLE_PLATFORM")) {
		return;
	}
	// Old Intel WGL drivers blit SwapBuffers output at style frame offset,
	// ignoring custom WM_NCCALCSIZE client area, so prefer ANGLE like Qt 5.
	qputenv("DESKTOP_APP_QT_OPENGL_DEFAULT", "1");
	qputenv("QT_OPENGL", "angle");
	if (!Platform::IsWindows8OrGreater()) {
		// Default D3D11 EGL display is absent without Platform Update.
		qputenv("QT_ANGLE_PLATFORM", "d3d9");
	}
#endif // Qt >= 6
	const auto path = Ui::Integration::Instance().angleBackendFilePath();
	if (path.isEmpty()) {
		return;
	}
	auto f = QFile(path);
	if (!f.open(QIODevice::ReadOnly)) {
		return;
	}
	auto bytes = f.read(32);
	const auto check = [&](const char *backend, ANGLE angle) {
		if (!bytes.startsWith(backend)) {
			return;
		}
		ResolvedANGLE = angle;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
		qputenv("DESKTOP_APP_QT_ANGLE_PLATFORM", backend);
#else // Qt < 6
		if (angle != ANGLE::D3D9 && !Platform::IsWindows8OrGreater()) {
			// D3D11 needs Platform Update, keep d3d9 default set above.
			ResolvedANGLE = ANGLE::D3D9;
			return;
		}
		// Qt 6 picks ANGLE backend by QT_ANGLE_PLATFORM, read lazily on
		// first context creation.
		qputenv("QT_ANGLE_PLATFORM", backend);
#endif // Qt >= 6
	};
	//check("gl", ANGLE::OpenGL);
	check("d3d9", ANGLE::D3D9);
	check("d3d11", ANGLE::D3D11);
	check("d3d11on12", ANGLE::D3D11on12);
	if (ResolvedANGLE == ANGLE::Auto) {
		LOG(("ANGLE Warning: Unknown backend: %1"
			).arg(QString::fromUtf8(bytes)));
	}
}

void ChangeANGLE(ANGLE backend) {
	const auto path = Ui::Integration::Instance().angleBackendFilePath();
	const auto write = [&](QByteArray backend) {
		auto f = QFile(path);
		if (!f.open(QIODevice::WriteOnly)) {
			LOG(("ANGLE Warning: Could not write to %1.").arg(path));
			return;
		}
		f.write(backend);
	};
	switch (backend) {
	case ANGLE::Auto: QFile(path).remove(); break;
	case ANGLE::D3D9: write("d3d9"); break;
	case ANGLE::D3D11: write("d3d11"); break;
	case ANGLE::D3D11on12: write("d3d11on12"); break;
	//case ANGLE::OpenGL: write("gl"); break;
	default: Unexpected("ANGLE backend value.");
	}
}

ANGLE CurrentANGLE() {
	return ResolvedANGLE;
}
#endif // DESKTOP_APP_USE_ANGLE

} // namespace Ui::GL
