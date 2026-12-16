#include "CtrlCore.h"

#ifdef GUI_WIN

namespace Upp {

#define LLOG(x)

HFONT  GetWin32Font(Font fnt, int angle);
extern StaticMutex sFontLock;

void SystemDraw::DrawTextOp(int x, int y, int angle, const wchar *text, Font font, Color ink,
                      int n, const int *dx) {
	Std(font);
	GuiLock __;
	COLORREF cr = GetColor(ink);
	if(cr != lastTextColor) {
		LLOG("Setting text color: " << ink);
		::SetTextColor(handle, lastTextColor = cr);
	}
	Mutex::Lock ___(sFontLock); // need this because of GetWin32Font
	HGDIOBJ orgfont = ::SelectObject(handle, GetWin32Font(font, angle));
	int ascent = font.Info().GetAscent();
	Vector<char16> text16 = ToUtf16(text, n);
	Vector<int> dx16;
	const int *dxp = dx;
	if(dx && text16.GetCount() != n) {
		dx16.Reserve(text16.GetCount());
		for(int i = 0; i < n; i++) {
			if((dword)text[i] >= 0x10000 && (dword)text[i] <= 0x10ffff) {
				dx16.Add(0);
				dx16.Add(dx[i]);
			}
			else
				dx16.Add(dx[i]);
		}
		dxp = dx16.begin();
	}
	if(angle) {
		double sina, cosa;
		Draw::SinCos(angle, sina, cosa);
		Size offset;
		::ExtTextOutW(handle, x + fround(ascent * sina), y + fround(ascent * cosa), 0, NULL, text16.begin(), text16.GetCount(), dxp);
	}
	else
		::ExtTextOutW(handle, x, y + ascent, 0, NULL, text16.begin(), text16.GetCount(), dxp);
	::SelectObject(handle, orgfont);
}

}

#endif
