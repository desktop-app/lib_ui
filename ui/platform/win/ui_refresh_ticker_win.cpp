// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "base/platform/win/base_windows_safe_library.h"
#include "base/platform/base_platform_info.h"
#include "base/flat_map.h"
#include "ui/platform/ui_platform_utility.h"

#include <QtGui/QGuiApplication>
#include <QtGui/QWindow>

#include <crl/crl_on_main.h>
#include <crl/crl_time.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <dxgi.h>

namespace Ui::Platform {
namespace {

constexpr auto kRetryTimeout = crl::time(1000);
constexpr auto kInstantWait = crl::profile_time(500);
constexpr auto kInstantWaitsLimit = 3;

using CreateFactory = HRESULT(WINAPI*)(REFIID, void**);

struct TickerState {
	explicit TickerState(Fn<void(crl::time)> tick) : tick(std::move(tick)) {
	}

	const Fn<void(crl::time)> tick;
	std::mutex mutex;
	std::condition_variable wake;
	HMONITOR monitor = nullptr;
	bool requested = false;
	bool quit = false;
	std::atomic<bool> stopped = false;
	std::atomic<bool> failed = false;
	std::atomic<crl::time> failedAt = 0;
};

class Outputs final {
public:
	~Outputs();

	[[nodiscard]] IDXGIOutput *find(HMONITOR monitor);

private:
	void clear();
	[[nodiscard]] bool collect();

	IDXGIFactory1 *_factory = nullptr;
	base::flat_map<HMONITOR, IDXGIOutput*> _outputs;

};

Outputs::~Outputs() {
	clear();
}

void Outputs::clear() {
	for (const auto &[monitor, output] : base::take(_outputs)) {
		output->Release();
	}
	if (const auto factory = base::take(_factory)) {
		factory->Release();
	}
}

bool Outputs::collect() {
	static const auto create = [] {
		auto result = CreateFactory();
		const auto library = base::Platform::SafeLoadLibrary(L"dxgi.dll");
		return base::Platform::LoadMethod(
			library,
			"CreateDXGIFactory1",
			result) ? result : nullptr;
	}();
	clear();
	if (!create
		|| FAILED(create(
			__uuidof(IDXGIFactory1),
			reinterpret_cast<void**>(&_factory)))) {
		_factory = nullptr;
		return false;
	}
	IDXGIAdapter1 *adapter = nullptr;
	for (auto a = UINT(0)
		; SUCCEEDED(_factory->EnumAdapters1(a, &adapter))
		; ++a) {
		IDXGIOutput *output = nullptr;
		for (auto o = UINT(0)
			; SUCCEEDED(adapter->EnumOutputs(o, &output))
			; ++o) {
			auto description = DXGI_OUTPUT_DESC();
			if (SUCCEEDED(output->GetDesc(&description))
				&& !_outputs.contains(description.Monitor)) {
				_outputs.emplace(description.Monitor, output);
			} else {
				output->Release();
			}
		}
		adapter->Release();
	}
	return true;
}

IDXGIOutput *Outputs::find(HMONITOR monitor) {
	const auto i = _outputs.find(monitor);
	if (i != end(_outputs) && _factory && _factory->IsCurrent()) {
		return i->second;
	} else if (!collect()) {
		return nullptr;
	}
	const auto j = _outputs.find(monitor);
	return (j != end(_outputs)) ? j->second : nullptr;
}

void Run(const std::shared_ptr<TickerState> &state) {
	auto outputs = Outputs();
	auto instantWaits = 0;
	auto lock = std::unique_lock(state->mutex);
	while (true) {
		state->wake.wait(lock, [&] {
			return state->quit || state->requested;
		});
		if (state->quit) {
			return;
		}
		const auto monitor = state->monitor;
		lock.unlock();

		const auto output = outputs.find(monitor);
		const auto started = crl::profile();
		const auto waited = output && SUCCEEDED(output->WaitForVBlank());
		const auto instant = (crl::profile() - started < kInstantWait);
		const auto now = crl::now();
		instantWaits = instant ? (instantWaits + 1) : 0;

		lock.lock();
		if (state->quit) {
			return;
		}
		state->requested = false;
		if (!waited || instantWaits >= kInstantWaitsLimit) {
			instantWaits = 0;
			state->failedAt = now;
			state->failed = true;
			continue;
		}
		crl::on_main([weak = std::weak_ptr(state), now] {
			const auto strong = weak.lock();
			if (strong && !strong->stopped) {
				strong->tick(now);
			}
		});
	}
}

[[nodiscard]] HMONITOR ActiveMonitor() {
	const auto monitorFor = [](not_null<QWindow*> window) {
		return MonitorFromWindow(
			reinterpret_cast<HWND>(window->winId()),
			MONITOR_DEFAULTTONEAREST);
	};
	if (const auto focused = QGuiApplication::focusWindow()) {
		return monitorFor(focused);
	}
	for (const auto window : QGuiApplication::topLevelWindows()) {
		if (window->handle() && window->isVisible()) {
			return monitorFor(window);
		}
	}
	return MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY);
}

class Ticker final : public RefreshTicker {
public:
	explicit Ticker(Fn<void(crl::time)> tick);
	~Ticker();

	[[nodiscard]] bool working() override;
	void request() override;

private:
	const std::shared_ptr<TickerState> _state;
	bool _started = false;

};

Ticker::Ticker(Fn<void(crl::time)> tick)
: _state(std::make_shared<TickerState>(std::move(tick))) {
}

Ticker::~Ticker() {
	_state->stopped = true;
	auto lock = std::unique_lock(_state->mutex);
	_state->quit = true;
	_state->wake.notify_one();
}

bool Ticker::working() {
	if (!_state->failed) {
		return true;
	} else if (crl::now() - _state->failedAt < kRetryTimeout) {
		return false;
	}
	_state->failed = false;
	return true;
}

void Ticker::request() {
	if (!::Platform::IsWindows8OrGreater() && GetCapture()) {
		auto info = GUITHREADINFO{ sizeof(GUITHREADINFO) };
		if (GetGUIThreadInfo(GetCurrentThreadId(), &info)
			&& (info.flags & GUI_INMOVESIZE)) {
			return;
		}
	}
	if (!_started) {
		_started = true;
		std::thread([state = _state] {
			SetThreadPriority(
				GetCurrentThread(),
				THREAD_PRIORITY_TIME_CRITICAL);
			Run(state);
		}).detach();
	}
	const auto monitor = ActiveMonitor();
	auto lock = std::unique_lock(_state->mutex);
	_state->monitor = monitor;
	_state->requested = true;
	_state->wake.notify_one();
}

} // namespace

std::unique_ptr<RefreshTicker> CreateRefreshTicker(
		Fn<void(crl::time)> tick) {
	return std::make_unique<Ticker>(std::move(tick));
}

} // namespace Ui::Platform
