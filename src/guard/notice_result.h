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

#ifndef SRC_GUARD_NOTICE_RESULT_H_
#define SRC_GUARD_NOTICE_RESULT_H_

namespace gxde::lock {

// Exit status of `gxde-lock-guard --notice` when the user asked for the
// regular lock screen again instead of unlocking the session. EX_TEMPFAIL:
// "temporary failure; user is invited to retry".
inline constexpr int kNoticeRetryExitCode = 75;

}  // namespace gxde::lock

#endif  // SRC_GUARD_NOTICE_RESULT_H_
