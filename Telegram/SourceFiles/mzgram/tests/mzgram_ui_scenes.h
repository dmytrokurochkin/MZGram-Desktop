/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#if defined _DEBUG || defined TDESKTOP_RELEASE_TEST_HARNESS

namespace MZGram::Test {

constexpr auto kSceneSelf = uint64(1000);
constexpr auto kSceneDirectChat = uint64(1001);
constexpr auto kSceneGroup = uint64(2001);
constexpr auto kSceneChannel = uint64(2002);
constexpr auto kSceneNewsChannel = uint64(2003);

struct Scene {
	QString name;
	QSize size;
	Fn<void()> open;
	bool popup = false;
	Fn<void()> afterSettle = nullptr;
	Fn<void()> cleanup = nullptr;
	Fn<QWidget*()> target = nullptr;
	crl::time settle = 0; // More than usual, for heavy animations.
};

// Pages and dialogs whose contents come only from a server: made-up data.
[[nodiscard]] std::vector<Scene> ServerDataScenes();

// News, lists and dialogs that need no server.
[[nodiscard]] std::vector<Scene> MoreScenes();

// Login, topics, replies, admin log, media viewer, stories, export. They
// add chats and stories to the account, so they go after all the others.
[[nodiscard]] std::vector<Scene> RestScenes();

// Three seconds of silence to play.
[[nodiscard]] QString SilentTrackFile();

} // namespace MZGram::Test

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
