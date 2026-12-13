// Copyright NKI/AVL 2026 
//
// SPDX-License-Identifier: BSD-2-Clause

#pragma once

enum class RunStatus
{
	UNDEFINED,
	REGISTERED,
	STARTING,
	QUEUED,
	RUNNING,
	STOPPING,
	STOPPED,
	ENDED,
	DELETING
};

