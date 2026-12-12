#pragma once
// プロジェクト全体で使う外部ヘッダをまとめたもの。
// 旧 System/include.h に相当するが、`using namespace std;` はしない。
// 標準ライブラリと OS のヘッダは PlatformBase.h。ここでは、それに SDL3 のラッパーを足す。

#include "PlatformBase.h"

// SDL3 のラッパー (描画・文字・入力・音・ウィンドウ)
#include "Sdl/Audio.h"
#include "Sdl/Font.h"
#include "Sdl/Graphics.h"
#include "Sdl/Input.h"
#include "Sdl/System.h"
