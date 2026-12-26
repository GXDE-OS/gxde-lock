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

#include <QTest>

#include "lock_guard.h"
#include "notice_result.h"

// A locker that exits with status 0 used to make the guard stop supervising
// unconditionally. That is only correct for one-shot requests, or when another
// locker already owns the session name. A daemon locker rejected by a stale
// instance lock must be restarted instead, otherwise Super+L stays dead for
// the rest of the session.
class GuardDecisionTest : public QObject {
  Q_OBJECT

 private slots:
  void OneShotRequestEndsGuard();
  void DaemonKeepsRunningWithoutOwner();
  void DaemonStopsWhenAnotherLockerOwnsSession();
  void NoticeExitStatuses();
};

void GuardDecisionTest::OneShotRequestEndsGuard() {
  QVERIFY(gxde::lock::LockGuard::CleanExitEndsGuard(false, false));
  QVERIFY(gxde::lock::LockGuard::CleanExitEndsGuard(false, true));
}

void GuardDecisionTest::DaemonKeepsRunningWithoutOwner() {
  QVERIFY(!gxde::lock::LockGuard::CleanExitEndsGuard(true, false));
}

void GuardDecisionTest::DaemonStopsWhenAnotherLockerOwnsSession() {
  QVERIFY(gxde::lock::LockGuard::CleanExitEndsGuard(true, true));
}

void GuardDecisionTest::NoticeExitStatuses() {
  using Exit = gxde::lock::LockGuard::NoticeExit;
  QVERIFY(gxde::lock::LockGuard::ClassifyNoticeExit(0) == Exit::kUnlocked);
  QVERIFY(gxde::lock::LockGuard::ClassifyNoticeExit(
              gxde::lock::kNoticeRetryExitCode << 8) == Exit::kRetry);
  QVERIFY(gxde::lock::LockGuard::ClassifyNoticeExit(1 << 8) ==
          Exit::kCrashed);
  QVERIFY(gxde::lock::LockGuard::ClassifyNoticeExit(1) == Exit::kCrashed);
  QVERIFY(gxde::lock::LockGuard::ClassifyNoticeExit(9) == Exit::kCrashed);
}

QTEST_GUILESS_MAIN(GuardDecisionTest)

#include "GuardDecisionTest.moc"
