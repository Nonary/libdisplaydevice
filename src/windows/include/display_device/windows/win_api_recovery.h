#pragma once

#include <chrono>
#include <exception>
#include <functional>

namespace display_device {
  enum class DisplayRecoveryBehavior {
    Automatic,
    Skip,
  };

  struct DisplayQueryStopped: std::exception {
    const char *what() const noexcept override {
      return "Display query stopped";
    }
  };

  struct DisplayQueryCancellation {
    std::function<bool()> stopped;
    std::function<bool(std::chrono::milliseconds)> wait_for_stop;
  };

  // Display operations can throw DisplayQueryStopped when cancellation is enabled.
  class DisplayRecoveryBehaviorGuard {
   public:
    explicit DisplayRecoveryBehaviorGuard(
      DisplayRecoveryBehavior behavior,
      DisplayQueryCancellation cancellation = {}
    );
    DisplayRecoveryBehaviorGuard(const DisplayRecoveryBehaviorGuard &) = delete;
    DisplayRecoveryBehaviorGuard &operator=(const DisplayRecoveryBehaviorGuard &) = delete;
    ~DisplayRecoveryBehaviorGuard();

   private:
    DisplayQueryCancellation m_cancellation;
    DisplayRecoveryBehavior m_previous_behavior;
    const DisplayQueryCancellation *m_previous_cancellation;
  };

  namespace detail {
    // Defer cancellation during display changes that must finish and during rollback.
    class DisplayQueryCancellationPause {
     public:
      DisplayQueryCancellationPause() noexcept;
      DisplayQueryCancellationPause(const DisplayQueryCancellationPause &) = delete;
      DisplayQueryCancellationPause &operator=(const DisplayQueryCancellationPause &) = delete;
      ~DisplayQueryCancellationPause();

     private:
      const DisplayQueryCancellation *m_previous;
    };

    DisplayRecoveryBehavior current_display_recovery_behavior();
  }  // namespace detail

  void check_display_query_stop();
  void wait_for_display_query_retry(
    std::chrono::milliseconds delay,
    const std::function<void(std::chrono::milliseconds)> &sleep = {}
  );
}  // namespace display_device
