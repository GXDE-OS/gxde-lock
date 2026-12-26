/*
 * Copyright (C) 2026 CharOfString <root@charofstring.cc>
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef SRC_GUARD_LOCK_GUARD_H_
#define SRC_GUARD_LOCK_GUARD_H_

#include <sys/types.h>

#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QStringList>

namespace gxde::lock {

// Keeps a locker running for the session. A locker that dies while the
// screen is locked would leave a Wayland session locked by nobody (the
// compositor keeps it locked and nothing can unlock it), so the guard starts
// a replacement that takes the lock over at once. When the locker keeps
// crashing, the guard holds the lock with a minimal notice instead, which
// tells the user how to unlock from a text console or to try the lock screen
// again.
class LockGuard {
 public:
  // |locker| is started with |args|; |notice| is the command that shows the
  // crash notice (this binary with --notice).
  LockGuard(QString locker, QStringList args, QString notice);

  // Returns once the locker exits on its own or the guard is told to stop.
  int Run();

  // Whether a locker that exited with status 0 means there is nothing left to
  // guard. A one-shot request is finished; a daemon locker only stops when
  // another process already owns the session name. A daemon locker that exits
  // without an owner was rejected by a stale instance lock (for example right
  // after a crash), so the guard must restart it instead of giving up.
  // Exposed for unit tests.
  static bool CleanExitEndsGuard(bool daemon_requested, bool session_owned);

  // What the crash notice's exit status means to the guard: the session was
  // unlocked, the user asked for the lock screen again, or the notice itself
  // died.
  enum class NoticeExit { kUnlocked, kRetry, kCrashed };
  static NoticeExit ClassifyNoticeExit(int status);

 private:
  enum class Mode { kAsRequested, kDaemon, kLocked, kNotice };

  QStringList CommandFor(Mode mode) const;
  pid_t Spawn(const QStringList& command);
  int WaitFor(pid_t pid);
  // Records a crash; true once crashes come too fast to keep restarting.
  bool CrashLoop();
  // Whether some process (possibly another locker) owns the session name.
  static bool SessionOwned();

  const QString locker_;
  const QStringList args_;
  const QString notice_;
  QElapsedTimer clock_;
  QList<qint64> crashes_ms_;
};

}  // namespace gxde::lock

#endif  // SRC_GUARD_LOCK_GUARD_H_
