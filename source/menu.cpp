/****************************************************************************
 * Snes9x Nintendo Wii/GameCube Port
 *
 * Tantric 2008-2023
 * InfiniteBlueGX May-December 2022
 * NiuuS 2016-2023
 *
 * menu.cpp
 *
 * Menu flow routines - handles all menu logic
 ***************************************************************************/

#include <gccore.h>
#include <time.h>
#include <ogc/lwp_watchdog.h>
#include <ogcsys.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef HW_RVL
#include <di/di.h>
#include <wiiuse/wpad.h>
#endif

#include "snes9x/port.h"
#include "snes9xrx.h"
#include "video.h"
#include "filebrowser.h"
#include "gcunzip.h"
#include "networkop.h"
#include "coverdownload.h"
#include "gamemeta.h"
#include "retroachievements.h"
#include "fileop.h"
#include "sram.h"
#include "freeze.h"
#include "preferences.h"
#include "button_mapping.h"
#include "input.h"
#include "filter.h"
#include "filelist.h"
#include "gui/gui.h"
#include "menu.h"
#include "utils/gettext.h"
#include "utils/FreeTypeGX.h"

#include "snes9x/snes9x.h"
#include "snes9x/fxemu.h"
#include "snes9x/memmap.h"
#include "snes9x/apu/apu.h"
#include "snes9x/cheats.h"
#ifdef HW_RVL
#include "utils/hidpad.h"
#endif

extern SCheatData Cheat;
extern void ToggleCheat(uint32);

#define THREAD_SLEEP 100

#ifdef HW_RVL
static GuiImageData * pointer[4];
#endif

#ifdef HW_RVL
	#include "mem2.h"

	#define MEM_ALLOC(A) (u8*)mem2_malloc(A)
	#define MEM_DEALLOC(A) mem2_free(A)
#else
#ifdef USE_VM
	#include "vmalloc.h"
	#define MEM_ALLOC(A) (u8*)vm_malloc(A)
	#define MEM_DEALLOC(A) vm_free(A)
 #else
	#define MEM_ALLOC(A) (u8*)memalign(32, A)
	#define MEM_DEALLOC(A) free(A)
#endif
#endif

static GuiTrigger * trigA = NULL;
static GuiTrigger * trig2 = NULL;

static GuiButton * btnLogo = NULL;
#ifdef HW_RVL
static GuiButton * batteryBtn[4];
#endif
static GuiImageData * gameScreen = NULL;
static GuiImage * gameScreenImg = NULL;
static GuiImage * bgTopImg = NULL;
static GuiImage * bgBottomImg = NULL;
static GuiSound * bgMusic = NULL;
static GuiSound * enterSound = NULL;
static GuiSound * exitSound = NULL;
static GuiWindow * mainWindow = NULL;
static GuiText * settingText = NULL;
static GuiText * settingText2 = NULL;
static int lastMenu = MENU_NONE;
static int mapMenuCtrl = 0;
static int mapMenuCtrlSNES = 0;

static lwp_t guithread = LWP_THREAD_NULL;
static lwp_t progressthread = LWP_THREAD_NULL;
// Own stacks: with a NULL stack, libogc 2.3.1 gives a thread only 8 KB, taken
// from the same kernel heap as the Wiimote driver's buffers. The GUI thread
// (pad polling and drawing) needs about 19 KB, so it overflowed into that
// heap: scrambled Nunchuk calibration (menu selection drifting away from the
// pointer) and crashes in the Wiimote handshake.
static u8 guistack[64*1024] ATTRIBUTE_ALIGN(32);
static u8 progressstack[32*1024] ATTRIBUTE_ALIGN(32);
static bool guiHalt = true;
static int showProgress = 0;

static char progressTitle[101];
static char progressMsg[201];
static int progressDone = 0;
static int progressTotal = 0;
static bool showCredits = false;
static bool buttonMappingCancelled = false;

u8 * bg_music;
u32 bg_music_size;

/****************************************************************************
 * ResumeGui
 *
 * Signals the GUI thread to start, and resumes the thread. This is called
 * after finishing the removal/insertion of new elements, and after initial
 * GUI setup.
 ***************************************************************************/
static void
ResumeGui()
{
	guiHalt = false;
	LWP_ResumeThread (guithread);
}

/****************************************************************************
 * HaltGui
 *
 * Signals the GUI thread to stop, and waits for GUI thread to stop
 * This is necessary whenever removing/inserting new elements into the GUI.
 * This eliminates the possibility that the GUI is in the middle of accessing
 * an element that is being changed.
 ***************************************************************************/
static void
HaltGui()
{
	guiHalt = true;

	// wait for thread to finish
	while(!LWP_ThreadIsSuspended(guithread))
		usleep(THREAD_SLEEP);
}

static void ResetText()
{
	LoadLanguage();

	if(mainWindow)
	{
		HaltGui();
		mainWindow->ResetText();
		ResumeGui();
	}
}


#ifdef HW_RVL
// jp.ttf and ko.ttf (next to the app) also draw the Japanese and Korean
// characters of file names, whatever language the menu is in. Called once the
// settings are loaded, when the app's folder is known.
static void LoadFallbackFonts()
{
	static const char *fallbackNames[2] = { "jp.ttf", "ko.ttf" };
	for(int k = 0; k < 2; k++)
	{
		char fpath[1100];
		snprintf(fpath, sizeof(fpath), "%s/%s", appPath, fallbackNames[k]);
		struct stat fst;
		if(stat(fpath, &fst) == 0 && fst.st_size > 0 && strlen(fpath) < 500)
		{
			HaltGui();
			AddFallbackFont(k, fpath);   // read from the card as needed, not kept in memory
			ResumeGui();
		}
	}
}
#endif
static int currentLanguage = -1;

void ChangeLanguage() {
	if(currentLanguage == GCSettings.language) {
		return;
	}

	if(GCSettings.language == LANG_JAPANESE || GCSettings.language == LANG_KOREAN) {
#ifdef HW_RVL
		char filepath[MAXPATHLEN];

		switch(GCSettings.language) {
			case LANG_KOREAN:
				sprintf(filepath, "%s/ko.ttf", appPath);
				break;
			case LANG_JAPANESE:
				sprintf(filepath, "%s/jp.ttf", appPath);
				break;
		}

		size_t fontSize = LoadFont(filepath);

		if(fontSize > 0) {
			HaltGui();
			DeinitFreeType();
			InitFreeType((u8*)ext_font_ttf, fontSize);
		}
		else {
			GCSettings.language = currentLanguage;
		}
#else
	GCSettings.language = currentLanguage;
	ErrorPrompt("Unsupported language!");
#endif
	}
#ifdef HW_RVL
	else {
		if(ext_font_ttf != NULL) {
			HaltGui();
			DeinitFreeType();
			mem2_free(ext_font_ttf);
			ext_font_ttf = NULL;
			InitFreeType((u8*)font_ttf, font_ttf_size);
		}
	}
#endif
	ResetText();
	currentLanguage = GCSettings.language;
}

/****************************************************************************
 * WindowPrompt
 *
 * Displays a prompt window to user, with information, an error message, or
 * presenting a user with a choice
 ***************************************************************************/
// bCancels: B / 1 close the prompt and return -1, instead of choosing the
// second button (WindowPrompt).
static int
WindowPromptEx(const char *title, const char *msg, const char *btn1Label, const char *btn2Label, bool bCancels)
{
	if(!mainWindow || ExitRequested || ShutdownRequested)
		return bCancels ? -1 : 0;

	int choice = -1;

	GuiWindow promptWindow(448,288);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	promptWindow.SetPosition(0, -10);
	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_prompt_png);
	GuiImageData btnOutlineOver(button_prompt_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiImageData dialogBox(dialogue_box_png);
	GuiImage dialogBoxImg(&dialogBox);

	GuiText titleTxt(title, 26, (GXColor){30, 136, 229, 255});
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,14);
	GuiText msgTxt(msg, 26, (GXColor){0, 0, 0, 255});
	msgTxt.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	msgTxt.SetPosition(0,-20);
	msgTxt.SetWrap(true, 430);

	GuiText btn1Txt(btn1Label, 22, (GXColor){0, 0, 0, 255});
	GuiImage btn1Img(&btnOutline);
	GuiImage btn1ImgOver(&btnOutlineOver);
	GuiButton btn1(btnOutline.GetWidth(), btnOutline.GetHeight());

	if(btn2Label)
	{
		btn1.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
		btn1.SetPosition(20, -25);
	}
	else
	{
		btn1.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
		btn1.SetPosition(0, -25);
		if(!bCancels)
		{
			btn1.SetTrigger(&trigB);
			btn1.SetTrigger(&trig1);
		}
	}

	btn1.SetLabel(&btn1Txt);
	btn1.SetImage(&btn1Img);
	btn1.SetImageOver(&btn1ImgOver);
	btn1.SetSoundOver(&btnSoundOver);
	btn1.SetSoundClick(&btnSoundClick);
	btn1.SetTrigger(trigA);
	btn1.SetTrigger(trig2);
	btn1.SetState(STATE_SELECTED);
	btn1.SetEffectGrow();

	GuiText btn2Txt(btn2Label, 22, (GXColor){0, 0, 0, 255});
	GuiImage btn2Img(&btnOutline);
	GuiImage btn2ImgOver(&btnOutlineOver);
	GuiButton btn2(btnOutline.GetWidth(), btnOutline.GetHeight());
	btn2.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	btn2.SetPosition(-20, -25);
	btn2.SetLabel(&btn2Txt);
	btn2.SetImage(&btn2Img);
	btn2.SetImageOver(&btn2ImgOver);
	btn2.SetSoundOver(&btnSoundOver);
	btn2.SetSoundClick(&btnSoundClick);
	btn2.SetTrigger(trigA);
	btn2.SetTrigger(trig2);
	btn2.SetEffectGrow();

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&msgTxt);
	promptWindow.Append(&btn1);

	if(btn2Label)
	{
		promptWindow.Append(&btn2);
		if(!bCancels)
		{
			btn2.SetTrigger(&trigB);
			btn2.SetTrigger(&trig1);
		}
	}

	GuiButton cancelBtn(1, 1);   // invisible: B / 1
	cancelBtn.SetSelectable(false);
	if(bCancels)
	{
		cancelBtn.SetTrigger(&trigB);
		cancelBtn.SetTrigger(&trig1);
		promptWindow.Append(&cancelBtn);
	}

	promptWindow.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_IN, 50);
	CancelAction();
	HaltGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(&promptWindow);
	mainWindow->ChangeFocus(&promptWindow);
	if(btn2Label)
	{
		btn1.ResetState();
		btn2.SetState(STATE_SELECTED);
	}
	ResumeGui();

	while(choice == -1)
	{
		usleep(THREAD_SLEEP);

		if(btn1.GetState() == STATE_CLICKED)
			choice = 1;
		else if(btn2.GetState() == STATE_CLICKED)
			choice = 0;
		else if(bCancels && cancelBtn.GetState() == STATE_CLICKED)
			choice = -2;
	}

	promptWindow.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 50);
	while(promptWindow.GetEffect() > 0) usleep(THREAD_SLEEP);
	HaltGui();
	mainWindow->Remove(&promptWindow);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
	return choice == -2 ? -1 : choice;
}

int
WindowPrompt(const char *title, const char *msg, const char *btn1Label, const char *btn2Label)
{
	return WindowPromptEx(title, msg, btn1Label, btn2Label, false);
}

// The game information comes along with images: once, when there is none yet
// on the card and the network is up (the images just came through it).
static void FetchGameInfoAlong()
{
	if(!Meta_HaveCache() && NetworkStatus() == 2)
		Meta_Download();
}

// Plus on a game list: covers, screenshots and artwork for the selected game
// or the whole folder, in one go. Returns true when an image was saved (the
// caller reloads its previews).
static bool CoverDownloadPrompt()
{
	if(browser.numEntries <= 0)
		return false;
	const char *title = "Images";
	bool game = !browserList[browser.selIndex].isdir;
	int choice;
	if(game)
	{
		choice = WindowPromptEx(title, "Download from the internet? (B: cancel)", "This game", "All games", true);
		if(choice < 0)
			return false;
		bool got = DownloadCovers(choice == 0);
		FetchGameInfoAlong();
		return got;
	}
	choice = WindowPromptEx(title, "Download for the games in this folder? (B: cancel)", "All games", NULL, true);
	bool got = choice == 1 && DownloadCovers(true);
	if(choice == 1)
		FetchGameInfoAlong();
	return got;
}

// The selected game's three images (screenshot, cover, artwork), one after the
// other, and the game information with them. True when any image was saved.
static bool DownloadImagesOfSelection()
{
	if(browser.numEntries <= 0 || browserList[browser.selIndex].isdir)
		return false;
	bool any = DownloadCovers(false);   // all three types
	FetchGameInfoAlong();
	return any;
}

/****************************************************************************
 * UpdateGUI
 *
 * Primary thread to allow GUI to respond to state changes, and draws GUI
 ***************************************************************************/

static void *
UpdateGUI (void *arg)
{
	int i;

	while(1)
	{
		if(guiHalt)
			LWP_SuspendThread(guithread);

		UpdatePads();
		mainWindow->Draw();

		if (mainWindow->GetState() != STATE_DISABLED)
			mainWindow->DrawTooltip();

		#ifdef HW_RVL
		i = 3;
		do
		{
			if(userInput[i].wpad->ir.valid) {
				Menu_DrawImg(userInput[i].wpad->ir.x-48, userInput[i].wpad->ir.y-48, 96, 96, pointer[i]->GetImage(), userInput[i].wpad->ir.angle, 1, 1, 255);
			}
			--i;
		} while(i>=0);
		#endif

		Menu_Render();

		mainWindow->Update(&userInput[3]);
		mainWindow->Update(&userInput[2]);
		mainWindow->Update(&userInput[1]);
		mainWindow->Update(&userInput[0]);

		if(ExitRequested || ShutdownRequested)
		{
			for(i = 0; i <= 255; i += 15)
			{
				mainWindow->Draw();
				Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, (u8)i},1);
				Menu_Render();
			}
			ExitApp();
		}
		usleep(THREAD_SLEEP);
	}
	return NULL;
}

/****************************************************************************
 * ProgressWindow
 *
 * Opens a window, which displays progress to the user. Can either display a
 * progress bar showing % completion, or a throbber that only shows that an
 * action is in progress.
 ***************************************************************************/
static int progsleep = 0;

static void
ProgressWindow(char *title, char *msg)
{
	GuiWindow promptWindow(448,288);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	promptWindow.SetPosition(0, -10);
	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_png);
	GuiImage dialogBoxImg(&dialogBox);

	GuiImageData progressbarOutline(progressbar_outline_png);
	GuiImage progressbarOutlineImg(&progressbarOutline);
	progressbarOutlineImg.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	progressbarOutlineImg.SetPosition(25, 40);

	GuiImageData progressbarEmpty(progressbar_empty_png);
	GuiImage progressbarEmptyImg(&progressbarEmpty);
	progressbarEmptyImg.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	progressbarEmptyImg.SetPosition(25, 40);
	progressbarEmptyImg.SetTile(100);

	GuiImageData progressbar(progressbar_png);
	GuiImage progressbarImg(&progressbar);
	progressbarImg.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	progressbarImg.SetPosition(25, 40);

	GuiImageData throbber(throbber_png);
	GuiImage throbberImg(&throbber);
	throbberImg.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	throbberImg.SetPosition(0, 40);

	GuiText titleTxt(title, 26, (GXColor){30, 136, 229, 255});
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,14);
	GuiText msgTxt(msg, 26, (GXColor){0, 0, 0, 255});
	msgTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	msgTxt.SetPosition(0,80);

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&msgTxt);

	if(showProgress == 1)
	{
		promptWindow.Append(&progressbarEmptyImg);
		promptWindow.Append(&progressbarImg);
		promptWindow.Append(&progressbarOutlineImg);
	}
	else
	{
		promptWindow.Append(&throbberImg);
	}

	// wait to see if progress flag changes soon
	progsleep = 400000;

	while(progsleep > 0)
	{
		if(!showProgress)
			break;
		usleep(THREAD_SLEEP);
		progsleep -= THREAD_SLEEP;
	}

	if(!showProgress)
		return;

	HaltGui();
	int oldState = mainWindow->GetState();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(&promptWindow);
	mainWindow->ChangeFocus(&promptWindow);
	ResumeGui();

	float angle = 0;
	u32 count = 0;

	while(showProgress)
	{
		progsleep = 20000;

		while(progsleep > 0)
		{
			if(!showProgress)
				break;
			usleep(THREAD_SLEEP);
			progsleep -= THREAD_SLEEP;
		}

		if(showProgress == 1)
		{
			progressbarImg.SetTile(100*progressDone/progressTotal);
		}
		else if(showProgress == 2)
		{
			if(count % 5 == 0)
			{
				angle+=45.0f;
				if(angle >= 360.0f)
					angle = 0;
				throbberImg.SetAngle(angle);
			}
			++count;
		}
	}

	HaltGui();
	mainWindow->Remove(&promptWindow);
	mainWindow->SetState(oldState);
	ResumeGui();
}

static void * ProgressThread (void *arg)
{
	while(1)
	{
		if(!showProgress)
			LWP_SuspendThread (progressthread);

		ProgressWindow(progressTitle, progressMsg);
		usleep(THREAD_SLEEP);
	}
	return NULL;
}

/****************************************************************************
 * InitGUIThread
 *
 * Startup GUI threads
 ***************************************************************************/
void
InitGUIThreads()
{
	LWP_CreateThread (&guithread, UpdateGUI, NULL, guistack, sizeof(guistack), 70);
	LWP_CreateThread (&progressthread, ProgressThread, NULL, progressstack, sizeof(progressstack), 40);
}

/****************************************************************************
 * CancelAction
 *
 * Signals the GUI progress window thread to halt, and waits for it to
 * finish. Prevents multiple progress window events from interfering /
 * overriding each other.
 ***************************************************************************/
void
CancelAction()
{
	showProgress = 0;

	// wait for thread to finish
	while(!LWP_ThreadIsSuspended(progressthread))
		usleep(THREAD_SLEEP);
}

/****************************************************************************
 * ShowProgress
 *
 * Updates the variables used by the progress window for drawing a progress
 * bar. Also resumes the progress window thread if it is suspended.
 ***************************************************************************/
void
ShowProgress (const char *msg, int done, int total)
{
	if(!mainWindow || ExitRequested || ShutdownRequested)
		return;

	if(total < (256*1024))
		return;
	else if(done > total) // this shouldn't happen
		done = total;

	if(done/total > 0.99)
		done = total;

	if(showProgress != 1)
		CancelAction(); // wait for previous progress window to finish

	snprintf(progressMsg, 200, "%s", msg);
	sprintf(progressTitle, "Please Wait");
	showProgress = 1;
	progressTotal = total;
	progressDone = done;
	LWP_ResumeThread (progressthread);
}

/****************************************************************************
 * ShowAction
 *
 * Shows that an action is underway. Also resumes the progress window thread
 * if it is suspended.
 ***************************************************************************/
void
ShowAction (const char *msg)
{
	if(!mainWindow || ExitRequested || ShutdownRequested)
		return;

	if(showProgress != 0)
		CancelAction(); // wait for previous progress window to finish

	snprintf(progressMsg, 200, "%s", msg);
	sprintf(progressTitle, "Please Wait");
	showProgress = 2;
	progressDone = 0;
	progressTotal = 0;
	LWP_ResumeThread (progressthread);
}

void ErrorPrompt(const char *msg)
{
	WindowPrompt("Error", msg, "OK", NULL);
}

int ErrorPromptRetry(const char *msg)
{
	return WindowPrompt("Error", msg, "Retry", "Cancel");
}

void InfoPrompt(const char *msg)
{
	WindowPrompt("Information", msg, "OK", NULL);
}

/****************************************************************************
 * AutoSave
 *
 * Automatically saves SRAM/Snapshot when returning from in-game to the menu
 ***************************************************************************/
void AutoSave()
{
	if (GCSettings.AutoSave == 1)
	{
		SaveSRAMAuto(SILENT);
	}
	else if (GCSettings.AutoSave == 2)
	{
		if (WindowPrompt("Save", "Save Snapshot?", "Save", "Don't Save") )
			SaveSnapshotAuto(NOTSILENT);
	}
	else if (GCSettings.AutoSave == 3)
	{
		if (WindowPrompt("Save", "Save SRAM and Snapshot?", "Save", "Don't Save") )
		{
			SaveSRAMAuto(NOTSILENT);
			SaveSnapshotAuto(NOTSILENT);
		}
	}
}

/****************************************************************************
 * OnScreenKeyboard
 *
 * Opens an on-screen keyboard window, with the data entered being stored
 * into the specified variable.
 ***************************************************************************/
static void OnScreenKeyboard(char * var, u32 maxlen, bool masked = false)
{
	int save = -1;

	GuiKeyboard keyboard(var, maxlen);
	if(masked)
		keyboard.SetMasked(true);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiText okBtnTxt("OK", 22, (GXColor){0, 0, 0, 255});
	GuiImage okBtnImg(&btnOutline);
	GuiImage okBtnImgOver(&btnOutlineOver);
	GuiButton okBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	okBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	okBtn.SetPosition(25, -25);

	okBtn.SetLabel(&okBtnTxt);
	okBtn.SetImage(&okBtnImg);
	okBtn.SetImageOver(&okBtnImgOver);
	okBtn.SetSoundOver(&btnSoundOver);
	okBtn.SetSoundClick(&btnSoundClick);
	okBtn.SetTrigger(trigA);
	okBtn.SetTrigger(trig2);
	okBtn.SetEffectGrow();

	GuiText cancelBtnTxt("Cancel", 22, (GXColor){0, 0, 0, 255});
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	cancelBtn.SetPosition(-25, -25);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetSoundOver(&btnSoundOver);
	cancelBtn.SetSoundClick(&btnSoundClick);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetTrigger(trig2);
	cancelBtn.SetEffectGrow();

	keyboard.Append(&okBtn);
	keyboard.Append(&cancelBtn);

	HaltGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(&keyboard);
	mainWindow->ChangeFocus(&keyboard);
	ResumeGui();

	while(save == -1)
	{
		usleep(THREAD_SLEEP);

		if(okBtn.GetState() == STATE_CLICKED)
			save = 1;
		else if(cancelBtn.GetState() == STATE_CLICKED)
			save = 0;
	}

	if(save)
	{
		snprintf(var, maxlen, "%s", keyboard.kbtextstr);
	}

	HaltGui();
	mainWindow->Remove(&keyboard);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
}

/****************************************************************************
 * SettingWindow
 *
 * Opens a new window, with the specified window element appended. Allows
 * for a customizable prompted setting.
 ***************************************************************************/
static int
SettingWindow(const char * title, GuiWindow * w)
{
	int save = -1;

	GuiWindow promptWindow(448,288);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	promptWindow.SetPosition(0, -10);
	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_png);
	GuiImage dialogBoxImg(&dialogBox);

	GuiText titleTxt(title, 26, (GXColor){30, 136, 229, 255});
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,14);

	GuiText okBtnTxt("OK", 22, (GXColor){0, 0, 0, 255});
	GuiImage okBtnImg(&btnOutline);
	GuiImage okBtnImgOver(&btnOutlineOver);
	GuiButton okBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	okBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	okBtn.SetPosition(20, -25);

	okBtn.SetLabel(&okBtnTxt);
	okBtn.SetImage(&okBtnImg);
	okBtn.SetImageOver(&okBtnImgOver);
	okBtn.SetSoundOver(&btnSoundOver);
	okBtn.SetSoundClick(&btnSoundClick);
	okBtn.SetTrigger(trigA);
	okBtn.SetTrigger(trig2);
	okBtn.SetEffectGrow();

	GuiText cancelBtnTxt("Cancel", 22, (GXColor){0, 0, 0, 255});
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	cancelBtn.SetPosition(-20, -25);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetSoundOver(&btnSoundOver);
	cancelBtn.SetSoundClick(&btnSoundClick);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetTrigger(trig2);
	cancelBtn.SetEffectGrow();

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&okBtn);
	promptWindow.Append(&cancelBtn);

	HaltGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(&promptWindow);
	mainWindow->Append(w);
	mainWindow->ChangeFocus(w);
	ResumeGui();

	while(save == -1)
	{
		usleep(THREAD_SLEEP);

		if(okBtn.GetState() == STATE_CLICKED)
			save = 1;
		else if(cancelBtn.GetState() == STATE_CLICKED)
			save = 0;
	}
	HaltGui();
	mainWindow->Remove(&promptWindow);
	mainWindow->Remove(w);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
	return save;
}

/****************************************************************************
 * WindowCredits
 * Display credits, legal copyright and licence
 *
 * THIS MUST NOT BE REMOVED OR DISABLED IN ANY DERIVATIVE WORK
 ***************************************************************************/
static void WindowCredits(void * ptr)
{
	if(btnLogo->GetState() != STATE_CLICKED && !showCredits)
		return;

	btnLogo->ResetState();

	bool exit = false;
	int i = 0;
	int y = 20;

	GuiWindow creditsWindow(screenwidth,screenheight);
	GuiWindow creditsWindowBox(580,448);
	creditsWindowBox.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

	GuiImageData creditsBox(credits_box_png);
	GuiImage creditsBoxImg(&creditsBox);
	creditsBoxImg.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	creditsWindowBox.Append(&creditsBoxImg);

	int numEntries = 30;
	GuiText * txt[numEntries];

	txt[i] = new GuiText("Credits", 28, (GXColor){0, 0, 0, 255});
	txt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_TOP); txt[i]->SetPosition(0,y); i++; y+=32;

	txt[i] = new GuiText("Based on Snes9x RX: https://github.com/niuus/Snes9xRX/", 16, (GXColor){0, 0, 0, 255});
	txt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_TOP); txt[i]->SetPosition(0,y); i++; y+=26;

	GuiText::SetPresets(16, (GXColor){0, 0, 0, 255}, 0, FTGX_JUSTIFY_LEFT | FTGX_ALIGN_TOP, ALIGN_LEFT, ALIGN_TOP);
	// this fork. \xe1 is an accented a: menu texts are Latin-1, like the language files
	txt[i] = new GuiText("Snes9x Lumen");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("Sebasti\xe1n Mauricio Cabrera");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("GitHub: SebastianMauricioC");
	txt[i]->SetPosition(330,y); i++; y+=26;

	txt[i] = new GuiText("Coding & artwork");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("NiuuS");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("Additional improvements");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("bladeoner, Zopenko");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("askotx, InfiniteBlueGX, others");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("Logotype");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("NiuuS");
	txt[i]->SetPosition(330,y); i++; y+=26;

	txt[i] = new GuiText("Snes9x GX Wii");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("Tantric (art by the3seashells)");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("Snes9x GX GameCube");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("SoftDev, crunchy2,");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("eke-eke, others");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("Snes9x");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("Snes9x Team");
	txt[i]->SetPosition(330,y); i++; y+=20;

	txt[i] = new GuiText("libogc / devkitPPC");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("shagkur & wintermute");
	txt[i]->SetPosition(330,y); i++; y+=20;
	txt[i] = new GuiText("FreeTypeGX");
	txt[i]->SetPosition(50,y); i++;
	txt[i] = new GuiText("Armin Tamzarian");
	txt[i]->SetPosition(330,y); i++;

	char wiiDetails[30];
	char wiiInfo[20];
	char controllerInfo[100];
	char hidPadInfo[48] = "";
	char raInfo[96] = "";

#ifdef HW_RVL
	if(!IsWiiU()) {
		sprintf(wiiInfo, "Wii");
	}
	else if(IsWiiUFastCPU()) {
		sprintf(wiiInfo, "vWii (1.215 GHz)");
	}
	else {
		sprintf(wiiInfo, "vWii (729 MHz)");
	}
	sprintf(wiiDetails, "IOS: %d / %s", IOS_GetVersion(), wiiInfo);
	snprintf(controllerInfo, sizeof(controllerInfo), "%s", GetUSBControllerInfo());
	snprintf(hidPadInfo, sizeof(hidPadInfo), "USB controllers: %s", HIDPad_Status());
	snprintf(raInfo, sizeof(raInfo), "%s", RA_Status());
#endif

	txt[i] = new GuiText(hidPadInfo, 14, (GXColor){0, 0, 0, 255});
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	txt[i]->SetPosition(20,-77); i++;
	txt[i] = new GuiText(raInfo, 14, (GXColor){0, 0, 0, 255});
	txt[i]->SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	txt[i]->SetMaxWidth(320);
	txt[i]->SetPosition(-20,-77); i++;
	txt[i] = new GuiText(controllerInfo, 14, (GXColor){0, 0, 0, 255});
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	txt[i]->SetPosition(20,-60); i++;
	txt[i] = new GuiText(wiiDetails, 14, (GXColor){0, 0, 0, 255});
	txt[i]->SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	txt[i]->SetPosition(-20,-40); i++;

	GuiText::SetPresets(12, (GXColor){0, 0, 0, 255}, 0, FTGX_JUSTIFY_CENTER | FTGX_ALIGN_TOP, ALIGN_CENTRE, ALIGN_BOTTOM);

	txt[i] = new GuiText("Snes9x - Copyright (c) Snes9x Team 1996 - 2023");
	txt[i]->SetPosition(0,-44); i++;
	txt[i] = new GuiText("This software is open source and may be copied, distributed, or modified");
	txt[i]->SetPosition(0,-32); i++;
	txt[i] = new GuiText("under the terms of the GNU General Public License (GPL) Version 2.");
	txt[i]->SetPosition(0,-20);

	for(i=0; i < numEntries; i++)
		creditsWindowBox.Append(txt[i]);

	creditsWindow.Append(&creditsWindowBox);

	while(!exit)
	{
		UpdatePads();

		gameScreenImg->Draw();
		bgBottomImg->Draw();
		bgTopImg->Draw();
		creditsWindow.Draw();

		#ifdef HW_RVL
		i = 3;
		do {	
			if(userInput[i].wpad->ir.valid) {
				Menu_DrawImg(userInput[i].wpad->ir.x-48, userInput[i].wpad->ir.y-48, 96, 96, pointer[i]->GetImage(), userInput[i].wpad->ir.angle, 1, 1, 255);
			}
			--i;
		} while(i >= 0);
		#endif

		Menu_Render();

		if((userInput[0].wpad->btns_d || userInput[0].pad.btns_d || userInput[0].wiidrcdata.btns_d) ||
		   (userInput[1].wpad->btns_d || userInput[1].pad.btns_d || userInput[1].wiidrcdata.btns_d) ||
		   (userInput[2].wpad->btns_d || userInput[2].pad.btns_d || userInput[2].wiidrcdata.btns_d) ||
		   (userInput[3].wpad->btns_d || userInput[3].pad.btns_d || userInput[3].wiidrcdata.btns_d))
		{
			exit = true;
			showCredits = false;
		}
		usleep(THREAD_SLEEP);
	}

	// clear buttons pressed
	for(i=0; i < 4; i++)
	{
		userInput[i].wiidrcdata.btns_d = 0;
		userInput[i].wpad->btns_d = 0;
		userInput[i].pad.btns_d = 0;
	}

	for(i=0; i < numEntries; i++)
		delete txt[i];
}

/****************************************************************************
 * MenuGameSelection
 *
 * Displays a list of games on the specified load device, and allows the user
 * to browse and select from this list.
 ***************************************************************************/
static char* getImageFolder()
{
	switch(GCSettings.PreviewImage)
	{
		case 1 : return GCSettings.CoverFolder; break;
		case 2 : return GCSettings.ArtworkFolder; break;
		default: return GCSettings.ScreenshotsFolder; break;
	}
}

/****************************************************************************
 * Menu layouts (Settings > Menu > Menu Layout)
 *
 * Sidebar: navigation panel on the left, game list and preview on the right.
 * Console: top bar with clock, a row of covers, round shortcut buttons.
 * Classic: the original Snes9x RX screen (MenuGameSelectionClassic).
 ***************************************************************************/
static const GXColor colText  = (GXColor){43, 47, 54, 255};
static const GXColor colMuted = (GXColor){120, 128, 140, 255};

#define BROWSER_FOLDER_CHANGED 1000

static bool GameDetailsScreen(bool &coversChanged);
static bool detailsCoversChanged = false;   // a cover was downloaded from the details: reload the previews

// A on a game: with Game Details on, its details first; "Play" there loads
// it. (Inside a 7z archive there is no details screen.)
static bool ProceedToLoad()
{
	if(!GCSettings.GameDetails || inSz)
		return true;
	bool cc = false;
	bool play = GameDetailsScreen(cc);
	if(cc)
		detailsCoversChanged = true;
	return play;
}

// Opens the selected folder or loads the selected game (same steps as the
// classic screen). Returns MENU_EXIT when a game was loaded,
// MENU_GAMESELECTION to rebuild the screen, BROWSER_FOLDER_CHANGED (the GUI
// is halted: reset the browser widget, then ResumeGui) or MENU_NONE.
static int OpenBrowserSelection()
{
	if(browserList[browser.selIndex].isdir || IsSz())
	{
		HaltGui();
		if(BrowserChangeFolder())
			return BROWSER_FOLDER_CHANGED;
		return MENU_GAMESELECTION;
	}

	if(!ProceedToLoad())
		return MENU_NONE;

	mainWindow->SetState(STATE_DISABLED);
	SavePrefs(SILENT);
	if(BrowserLoadFile())
		return MENU_EXIT;
	mainWindow->SetState(STATE_DEFAULT);
	return MENU_NONE;
}

// The Layout button of the game screens: the next layout (Sidebar, Console,
// Classic), saved, and the game screen built again with it.
static int CycleLayout()
{
	GCSettings.MenuLayout = (GCSettings.MenuLayout + 1) % MENU_LAYOUT_COUNT;
	SavePrefs(SILENT);
	return MENU_GAMESELECTION;
}

static void RestoreDefaultChrome()
{
	bgTopImg->SetVisible(true);
	bgBottomImg->SetVisible(true);
	btnLogo->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	btnLogo->SetPosition(-50, 24);
}

// A navigation entry of the sidebar: 136x40, icon and label.
struct SidebarItem
{
	GuiImage img, imgOver;
	GuiImage *icon;
	GuiText label;
	GuiButton btn;

	SidebarItem(GuiImageData *bg, GuiImageData *bgOver, GuiImageData *iconData, const char *text, int y, bool bottom)
		: img(bg), imgOver(bgOver), icon(NULL), label(text, 18, colText), btn(bg->GetWidth(), bg->GetHeight())
	{
		btn.SetAlignment(ALIGN_LEFT, bottom ? ALIGN_BOTTOM : ALIGN_TOP);
		btn.SetPosition(12, y);
		btn.SetImage(&img);
		btn.SetImageOver(&imgOver);
		label.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		label.SetPosition(46, 0);
		label.SetMaxWidth(bg->GetWidth() - 50);   // long translations are cut, not drawn past the sidebar
		btn.SetLabel(&label);
		if(iconData)
		{
			icon = new GuiImage(iconData);
			icon->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
			icon->SetPosition(16 + (24 - iconData->GetWidth()) / 2, 0);
			btn.SetIcon(icon);
		}
		btn.SetTrigger(trigA);
		btn.SetTrigger(trig2);
	}
	~SidebarItem() { delete icon; }
};

// Wi-Fi icon in the top bar of every layout: slashed grey while the network
// has not been started, filling up while it connects, full blue once it is
// up. (The Wii does not report signal strength: this shows the state.)
struct NetIcon
{
	GuiImageData dOff, d1, d2, d3, d4;
	GuiImage img;
	int shown;

	NetIcon() : dOff(net_off_png), d1(net_1_png), d2(net_2_png), d3(net_3_png), d4(net_4_png),
		img(&dOff), shown(0) {}

	void Update(u64 nowTicks)
	{
		int st = NetworkStatus();
		int level = (st == 2) ? 4 : (st == 1) ? 1 + (int)((ticks_to_millisecs(nowTicks) / 250) % 3) : 0;
		if(level == shown)
			return;
		shown = level;
		img.SetImage(level == 0 ? &dOff : level == 1 ? &d1 : level == 2 ? &d2 : level == 3 ? &d3 : &d4);
	}
};

/****************************************************************************
 * Game details
 *
 * 1 on a game of the list: what is known about the file (without loading
 * it into the emulator, so a running game is not touched) and, with
 * RetroAchievements on, its achievements, unlocked or not.
 ***************************************************************************/

struct RomInfo
{
	bool valid;
	char title[24];
	const char *map;
	u32 sramKB;
	const char *region;
	int version;
};

static void ParseRomHeader(const u8 *rom, u32 size, RomInfo &ri)
{
	static const char *regions[] = { "Japan", "USA", "Europe", "Scandinavia", "Finland", "Denmark", "France",
		"Netherlands", "Spain", "Germany", "Italy", "China", "Indonesia", "Korea", "Global", "Canada", "Brazil", "Australia" };
	static const u32 offs[3] = { 0x7FC0, 0xFFC0, 0x40FFC0 };   // LoROM, HiROM, ExHiROM
	memset(&ri, 0, sizeof(ri));
	for(int i = 0; i < 3; i++)
	{
		u32 o = offs[i];
		if(size < o + 0x20)
			continue;
		const u8 *h = rom + o;
		if(((h[0x1C] | (h[0x1D] << 8)) ^ (h[0x1E] | (h[0x1F] << 8))) != 0xFFFF)   // checksum and its complement
			continue;

		ri.valid = true;
		for(int c = 0; c < 21; c++)
			ri.title[c] = (h[c] >= 0x20 && h[c] < 0x7F) ? h[c] : ' ';
		for(int c = 20; c >= 0 && ri.title[c] == ' '; c--)
			ri.title[c] = 0;
		switch(h[0x15] & 0x0F)
		{
			case 0: ri.map = "LoROM"; break;
			case 1: ri.map = "HiROM"; break;
			case 2: ri.map = "LoROM + S-DD1"; break;
			case 3: ri.map = "LoROM + SA-1"; break;
			case 5: ri.map = "ExHiROM"; break;
			default: ri.map = "?"; break;
		}
		ri.sramKB = (h[0x18] > 0 && h[0x18] <= 12) ? (1u << h[0x18]) : 0;
		ri.region = h[0x19] < 18 ? regions[h[0x19]] : "?";
		ri.version = h[0x1B];
		return;
	}
}

// Reads the selected game's file into MEM2, never into the emulator's own
// buffer. The caller frees it. off: bytes of copier header to skip.
static u8 *ReadRomForDetails(u32 &off, u32 &size)
{
	off = size = 0;
	char path[MAXPATHLEN + 1];
	if(strlen(browser.dir) + strlen(browserList[browser.selIndex].filename) >= MAXPATHLEN)
		return NULL;
	snprintf(path, sizeof(path), "%s%s", browser.dir, browserList[browser.selIndex].filename);

	struct stat st;
	if(stat(path, &st) != 0 || st.st_size <= 0)
		return NULL;
	u32 cap = (u32)st.st_size + 0x20;   // just the file, not the 8 MB the game loader reserves
	if(cap > Memory.MAX_ROM_SIZE + 0x200)
		cap = Memory.MAX_ROM_SIZE + 0x200;
	// a .zip is unpacked into the buffer: it must hold the uncompressed ROM,
	// whose size the first entry's header gives (offset 22; 0 when a data
	// descriptor follows: then reserve the largest ROM)
	{
		FILE *zf = fopen(path, "rb");
		if(zf)
		{
			unsigned char hd[32];
			if(fread(hd, 1, 32, zf) == 32 && IsZipFile((char *)hd))
			{
				u32 un = hd[22] | (hd[23] << 8) | (hd[24] << 16) | ((u32)hd[25] << 24);
				cap = (un > 0 && un <= Memory.MAX_ROM_SIZE + 0x200) ? un + 0x20 : Memory.MAX_ROM_SIZE + 0x200;
			}
			fclose(zf);
		}
	}
	u8 *buf = (u8 *)mem2_malloc(cap);
	if(!buf)
		return NULL;
	size_t n = LoadFile((char *)buf, path, 0, cap, NOTSILENT);
	if(n == 0)
	{
		mem2_free(buf);
		return NULL;
	}
	if(n % 0x2000 == 0x200)
		off = 0x200;
	size = n - off;
	return buf;
}

struct DetailBtn
{
	GuiText txt;
	GuiImage img, over;
	GuiButton btn;

	DetailBtn(GuiImageData *a, GuiImageData *b, const char *label, int fontSize, GuiSound *so, GuiSound *sc)
		: txt(label, fontSize, (GXColor){0, 0, 0, 255}), img(a), over(b), btn(a->GetWidth(), a->GetHeight())
	{
		btn.SetLabel(&txt);
		btn.SetImage(&img);
		btn.SetImageOver(&over);
		btn.SetSoundOver(so);
		btn.SetSoundClick(sc);
		btn.SetTrigger(trigA);
		btn.SetTrigger(trig2);
		btn.SetEffectGrow();
	}
	// bottom row of the window
	void Bottom(int x)
	{
		btn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
		btn.SetPosition(x, -12);
	}
	void At(int x, int y)
	{
		btn.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		btn.SetPosition(x, y);
	}
};

#define ACH_ROWS 5
#define DET_W 616
#define DET_H 440
static const GXColor colWhite = (GXColor){255, 255, 255, 255};
static const GXColor colGreen = (GXColor){46, 160, 67, 255};
static const GXColor colPanel = (GXColor){238, 240, 243, 255};
static const GXColor colBand  = (GXColor){43, 47, 54, 255};

// One achievement of the list: a card with a stripe (green when unlocked),
// title, description, state and points.
struct AchRow
{
	GuiImage card, stripeOn, stripeOff, badge;
	GuiText title, desc, status, pts;
	u8 *buf;        // decoded badge (64x64)
	int loadedIdx;  // list index whose badge is in buf, -1 none
	int y;

	AchRow() : card(568, 52, colWhite), stripeOn(8, 52, colGreen), stripeOff(8, 52, (GXColor){190, 195, 203, 255}),
		title(NULL, 16, colText), desc(NULL, 13, colMuted), status(NULL, 13, colMuted), pts(NULL, 13, colMuted),
		buf(NULL), loadedIdx(-1), y(0)
	{
		GuiText *all[4] = { &title, &desc, &status, &pts };
		for(int k = 0; k < 4; k++)
			all[k]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		desc.SetWrap(true, 380, 2);
		title.SetMaxWidth(380);
		status.SetMaxWidth(100);
		pts.SetMaxWidth(100);
		badge.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		badge.SetVisible(false);
	}
	void Place(int yy)
	{
		y = yy;
		card.SetPosition(24, y);
		stripeOn.SetPosition(24, y);
		stripeOff.SetPosition(24, y);
		title.SetPosition(88, y);
		desc.SetPosition(88, y + 17);
		status.SetPosition(488, y + 8);
		pts.SetPosition(488, y + 27);
	}
	void Append(GuiWindow &w)
	{
		w.Append(&card);
		w.Append(&stripeOn);
		w.Append(&stripeOff);
		w.Append(&badge);
		w.Append(&title);
		w.Append(&desc);
		w.Append(&status);
		w.Append(&pts);
	}
	// shows the decoded badge in the left of the card (48 px)
	void ShowBadge(int w, int h, int idx)
	{
		float s = 42.0f / (w > h ? w : h);
		badge.SetImage(buf, w, h);
		badge.SetScale(s);
		badge.SetPosition(38, (int)(y + (52 - h * s) / 2));
		badge.SetVisible(true);
		loadedIdx = idx;
	}
	void Clear()
	{
		card.SetVisible(false);
		stripeOn.SetVisible(false);
		stripeOff.SetVisible(false);
		badge.SetVisible(false);
		loadedIdx = -1;
		title.SetText(NULL);
		desc.SetText(NULL);
		status.SetText(NULL);
		pts.SetText(NULL);
	}
	void Fill(const RA_Ach *a)
	{
		char line[32];
		card.SetVisible(true);
		badge.SetVisible(false);
		loadedIdx = -1;
		stripeOn.SetVisible(a->unlocked);
		stripeOff.SetVisible(!a->unlocked);
		title.SetText(a->title);
		title.SetColor(a->unlocked ? colText : colMuted);
		desc.SetText(a->desc);
		status.SetText(gettext(a->unlocked ? "Unlocked" : "Locked"));
		status.SetColor(a->unlocked ? colGreen : colMuted);
		snprintf(line, sizeof(line), gettext("%u pts"), (unsigned)a->points);
		pts.SetText(line);
	}
};

// A "label  value" line of the details.
struct InfoRow
{
	GuiText label, value;
	InfoRow(const char *name) : label(name, 14, colMuted), value(NULL, 16, colText)
	{
	}
	// label at x, value labelW further right (at most valueW wide)
	void Place(int x, int y, int labelW, int valueW)
	{
		label.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		label.SetPosition(x, y + 2);
		value.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		value.SetPosition(x + labelW, y);
		value.SetMaxWidth(valueW);
	}
	void Set(const char *s)
	{
		value.SetText(s && s[0] ? s : "-");
	}
};

// Returns true when "Play" was chosen; coversChanged when a cover was
// downloaded from here.
static bool GameDetailsScreen(bool &coversChanged)
{
	coversChanged = false;
	if(browserList[browser.selIndex].isdir || inSz)
		return false;

	// the file: header information, the CRC databases know it by and the
	// hash achievements know it by
	u32 off, size;
	u8 *buf = ReadRomForDetails(off, size);
	if(!buf)
	{
		WindowPrompt("Game details", "The file could not be read.", "OK", NULL);
		return false;
	}
	RomInfo ri;
	char hash[33] = "";
	ParseRomHeader(buf + off, size, ri);
	bool hashed = RA_HashBuffer(buf + off, size, hash);
	u32 crc = Meta_CRC32(buf + off, size);
	mem2_free(buf);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_prompt_png);
	GuiImageData btnOutlineOver(button_prompt_over_png);
	GuiImageData smallData(button_small_png);
	GuiImageData smallOverData(button_small_over_png);

	GuiTrigger trigB;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	GuiTrigger trigClose;   // 1 again: back to the list
	trigClose.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1 | WPAD_CLASSIC_BUTTON_X, PAD_BUTTON_X, WIIDRC_BUTTON_X);
	// up / down (turned with the Wiimote held sideways) turn the pages
	GuiTrigger trigPrev, trigNext;
	trigPrev.SetButtonOnlyTrigger(-1, (GCSettings.WiimoteOrientation ? WPAD_BUTTON_RIGHT : WPAD_BUTTON_UP) | WPAD_CLASSIC_BUTTON_UP, PAD_BUTTON_UP, WIIDRC_BUTTON_UP);
	trigNext.SetButtonOnlyTrigger(-1, (GCSettings.WiimoteOrientation ? WPAD_BUTTON_LEFT : WPAD_BUTTON_DOWN) | WPAD_CLASSIC_BUTTON_DOWN, PAD_BUTTON_DOWN, WIIDRC_BUTTON_DOWN);

	char line[200];

	// ================= details page =================
	GuiWindow detailsWin(DET_W, DET_H);
	detailsWin.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImage detBg(DET_W, DET_H, colPanel);
	GuiImage detBand(DET_W, 64, colBand);

	GuiText nameTxt(browserList[browser.selIndex].displayname, 24, colWhite);
	nameTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	nameTxt.SetPosition(24, 8);
	nameTxt.SetMaxWidth(568);
	GuiText subTxt(NULL, 15, (GXColor){190, 196, 206, 255});
	subTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	subTxt.SetPosition(24, 38);
	subTxt.SetMaxWidth(568);

	// The three images of the game (cover, screenshot, artwork), each in a
	// container shaped like the image, as on the game list.
	GuiImageData shapeData[3] = { GuiImageData(bg_preview_small_empty_png), GuiImageData(bg_preview_small_square_png), GuiImageData(bg_preview_small_wide_png) };
	GuiImage shapes[3][3];   // [slot][shape]
	GuiImage slotImg[3];
	GuiText slotNone[3] = { GuiText("No image", 14, colMuted), GuiText("No image", 14, colMuted), GuiText("No image", 14, colMuted) };
	GuiText slotCaption[3] = { GuiText("Cover", 13, colMuted), GuiText("Screenshot", 13, colMuted), GuiText("Artwork", 13, colMuted) };
	static const int slotKind[3] = { 1, 0, 2 };                    // download kinds: screenshots 0, covers 1, artwork 2
	const int SLOT_CY = 72 + 60;                                   // vertical centre of the strip
	const int slotCX[3] = { 24 + 95, 24 + 284, 24 + 473 };
	for(int k = 0; k < 3; k++)
	{
		for(int s = 0; s < 3; s++)
		{
			shapes[k][s].SetImage(&shapeData[s]);
			shapes[k][s].SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
			shapes[k][s].SetPosition(slotCX[k] - DET_W / 2, SLOT_CY - DET_H / 2);
		}
		slotImg[k].SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
		slotImg[k].SetPosition(slotCX[k] - DET_W / 2, SLOT_CY - DET_H / 2);
		slotNone[k].SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
		slotNone[k].SetPosition(slotCX[k] - DET_W / 2, SLOT_CY - DET_H / 2);
		slotCaption[k].SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
		slotCaption[k].SetPosition(slotCX[k] - DET_W / 2, 72 + 120 + 12 - DET_H / 2);
	}
	u8 *imgBuffer[3];
	for(int k = 0; k < 3; k++)
		imgBuffer[k] = MEM_ALLOC(640 * 480 * 4);

	// (re)loads the three images from the card
	struct SlotLoader
	{
		static void Load(u8 **buf, GuiImage slotImg[3], GuiText slotNone[3], GuiImage shapes[3][3])
		{
			static const float cscale[3] = { 0.44f, 0.9f, 1.0f };                          // container scale, to fit the 120 px strip
			static const float fit[3][2] = { { 116, 252 }, { 116, 116 }, { 116, 88 } };    // image area in each container
			static const int kinds[3] = { 1, 0, 2 };
			for(int k = 0; k < 3; k++)
			{
				const char *folder = kinds[k] == 0 ? GCSettings.ScreenshotsFolder : kinds[k] == 2 ? GCSettings.ArtworkFolder : GCSettings.CoverFolder;
				char path[MAXJOLIET + 1];
				snprintf(path, MAXJOLIET, "%s%s/%s.png", pathPrefix[GCSettings.LoadMethod], folder, browserList[browser.selIndex].displayname);
				int w, h, which = 2;   // wide container when there is no image
				bool have = DecodePNGFromFile(path, &w, &h, buf[k], 640, 480);
				if(have)
				{
					which = ImageShape(w, h);
					slotImg[k].SetImage(buf[k], w, h);
					slotImg[k].SetScale(MIN(fit[which][0] * cscale[which] / w, fit[which][1] * cscale[which] / h));
				}
				else
					slotImg[k].SetImage(NULL, 0, 0);
				slotImg[k].SetVisible(have);
				slotNone[k].SetVisible(!have);
				for(int s = 0; s < 3; s++)
				{
					shapes[k][s].SetVisible(s == which);
					shapes[k][s].SetScale(cscale[s]);
				}
			}
		}
	};
	SlotLoader::Load(imgBuffer, slotImg, slotNone, shapes);

	DetailBtn imagesBtn(&smallData, &smallOverData, "Get images", 17, &btnSoundOver, &btnSoundClick);
	imagesBtn.At(24 + 104 + 8, 318);

	// facts, in two columns
	InfoRow rowDev("Developer"), rowPub("Publisher"), rowYear("Released"), rowGenre("Genre"),
		rowPlayers("Players"), rowRegion("Region"), rowRom("ROM"), rowSave("Save RAM");
	InfoRow *left[4] = { &rowDev, &rowPub, &rowYear, &rowGenre };
	InfoRow *right[4] = { &rowPlayers, &rowRegion, &rowRom, &rowSave };
	for(int i = 0; i < 4; i++)
	{
		left[i]->Place(24, 216 + i * 24, 100, 175);
		right[i]->Place(316, 216 + i * 24, 100, 176);
	}
	InfoRow *rows[8] = { &rowDev, &rowPub, &rowYear, &rowGenre, &rowPlayers, &rowRegion, &rowRom, &rowSave };

	GameMeta meta;
	bool haveMeta = false;
	struct MetaFill
	{
		static void Apply(const GameMeta &m, bool have, InfoRow &dev, InfoRow &pub, InfoRow &year, InfoRow &genre, InfoRow &players, GuiText &sub, const char *fallback)
		{
			char s[64];
			dev.Set(have ? m.developer : NULL);
			pub.Set(have ? m.publisher : NULL);
			if(have && m.year)
				snprintf(s, sizeof(s), "%d", m.year);
			else
				s[0] = 0;
			year.Set(s);
			genre.Set(have ? m.genre : NULL);
			if(have && m.players)
				snprintf(s, sizeof(s), "%d", m.players);
			else
				s[0] = 0;
			players.Set(s);

			char t[160];
			t[0] = 0;
			if(have && m.developer[0])
				snprintf(t, sizeof(t), "%s", m.developer);
			if(have && m.year)
				snprintf(t + strlen(t), sizeof(t) - strlen(t), "%s%d", t[0] ? "  -  " : "", m.year);
			if(have && m.genre[0])
				snprintf(t + strlen(t), sizeof(t) - strlen(t), "%s%s", t[0] ? "  -  " : "", m.genre);
			sub.SetText(t[0] ? t : fallback);
		}
	};
	snprintf(line, sizeof(line), "%s", browserList[browser.selIndex].filename);
	haveMeta = Meta_Lookup(crc, meta);
	MetaFill::Apply(meta, haveMeta, rowDev, rowPub, rowYear, rowGenre, rowPlayers, subTxt, line);

	u32 mb10 = (size * 10 + 0x80000) / 0x100000;
	if(ri.valid)
	{
		snprintf(line, sizeof(line), "%s, %u.%u MB", ri.map, (unsigned)(mb10 / 10), (unsigned)(mb10 % 10));
		rowRom.Set(line);
		snprintf(line, sizeof(line), gettext("%s, version 1.%u"), ri.region, (unsigned)ri.version);
		rowRegion.Set(line);
		if(ri.sramKB)
		{
			snprintf(line, sizeof(line), "%u KB", (unsigned)ri.sramKB);
			rowSave.Set(line);
		}
		else
			rowSave.Set(NULL);
	}
	else
	{
		snprintf(line, sizeof(line), "%u.%u MB", (unsigned)(mb10 / 10), (unsigned)(mb10 % 10));
		rowRom.Set(line);
		rowRegion.Set(NULL);
		rowSave.Set(NULL);
	}

	DetailBtn infoBtn(&smallData, &smallOverData, haveMeta ? "Update info" : "Get info", 17, &btnSoundOver, &btnSoundClick);
	infoBtn.At(24, 318);
	GuiText infoHint(NULL, 13, colMuted);
	infoHint.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	infoHint.SetPosition(24, 360);
	infoHint.SetMaxWidth(230);

	// achievements summary
	GuiText achLabel("RetroAchievements", 14, colMuted);
	achLabel.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	achLabel.SetPosition(264, 318);
	GuiImage barBg(328, 12, (GXColor){214, 218, 224, 255});
	barBg.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	barBg.SetPosition(264, 337);
	GuiImage barFill(328, 12, colGreen);
	barFill.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	barFill.SetPosition(264, 337);
	GuiText achTxt(NULL, 15, colText);
	achTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	achTxt.SetPosition(264, 353);
	achTxt.SetMaxWidth(328);

	DetailBtn playBtn(&btnOutline, &btnOutlineOver, "Play", 22, &btnSoundOver, &btnSoundClick);
	DetailBtn achBtn(&btnOutline, &btnOutlineOver, "Achievements", 22, &btnSoundOver, &btnSoundClick);
	DetailBtn closeBtn(&btnOutline, &btnOutlineOver, "Close", 22, &btnSoundOver, &btnSoundClick);
	playBtn.Bottom(-204);
	achBtn.Bottom(0);
	closeBtn.Bottom(204);
	closeBtn.btn.SetTrigger(&trigB);
	closeBtn.btn.SetTrigger(&trigClose);

	detailsWin.Append(&detBg);
	detailsWin.Append(&detBand);
	detailsWin.Append(&nameTxt);
	detailsWin.Append(&subTxt);
	for(int k = 0; k < 3; k++)
	{
		for(int s = 0; s < 3; s++)
			detailsWin.Append(&shapes[k][s]);
		detailsWin.Append(&slotNone[k]);
		detailsWin.Append(&slotImg[k]);
		detailsWin.Append(&slotCaption[k]);
	}
	for(int i = 0; i < 8; i++)
	{
		detailsWin.Append(&rows[i]->label);
		detailsWin.Append(&rows[i]->value);
	}
	detailsWin.Append(&achLabel);
	detailsWin.Append(&barBg);
	detailsWin.Append(&barFill);
	detailsWin.Append(&achTxt);
	detailsWin.Append(&infoHint);
	detailsWin.Append(&infoBtn.btn);
	detailsWin.Append(&imagesBtn.btn);
	detailsWin.Append(&playBtn.btn);
	detailsWin.Append(&achBtn.btn);
	detailsWin.Append(&closeBtn.btn);

	// ================= achievements page =================
	GuiWindow listWin(DET_W, DET_H);
	listWin.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImage listBg(DET_W, DET_H, colPanel);
	GuiImage listBand(DET_W, 48, colBand);
	GuiText headTxt(NULL, 22, colWhite);
	headTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	headTxt.SetPosition(24, 10);
	headTxt.SetMaxWidth(430);
	GuiText pageTxt(NULL, 15, (GXColor){190, 196, 206, 255});
	pageTxt.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	pageTxt.SetPosition(-24, 16);
	GuiText sumTxt(NULL, 15, colText);
	sumTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	sumTxt.SetPosition(24, 54);
	sumTxt.SetMaxWidth(568);
	GuiImage sumBg(568, 8, (GXColor){214, 218, 224, 255});
	sumBg.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	sumBg.SetPosition(24, 76);
	GuiImage sumFill(568, 8, colGreen);
	sumFill.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	sumFill.SetPosition(24, 76);
	GuiText statusTxt(NULL, 20, colMuted);
	statusTxt.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	statusTxt.SetWrap(true, 520);
	AchRow achRows[ACH_ROWS];
	for(int i = 0; i < ACH_ROWS; i++)
		achRows[i].buf = MEM_ALLOC(64 * 64 * 4);
	listWin.Append(&listBg);
	listWin.Append(&listBand);
	listWin.Append(&headTxt);
	listWin.Append(&pageTxt);
	listWin.Append(&sumTxt);
	listWin.Append(&sumBg);
	listWin.Append(&sumFill);
	listWin.Append(&statusTxt);
	for(int i = 0; i < ACH_ROWS; i++)
	{
		achRows[i].Place(92 + i * 55);
		achRows[i].Append(listWin);
	}
	DetailBtn prevBtn(&btnOutline, &btnOutlineOver, "Previous", 22, &btnSoundOver, &btnSoundClick);
	DetailBtn nextBtn(&btnOutline, &btnOutlineOver, "Next", 22, &btnSoundOver, &btnSoundClick);
	DetailBtn backBtn(&btnOutline, &btnOutlineOver, "Back", 22, &btnSoundOver, &btnSoundClick);
	prevBtn.Bottom(-204);
	nextBtn.Bottom(0);
	backBtn.Bottom(204);
	backBtn.btn.SetTrigger(&trigB);
	backBtn.btn.SetTrigger(&trigClose);
	GuiButton upBtn(1, 1), downBtn(1, 1);   // invisible: up / down turn the pages
	upBtn.SetSelectable(false);
	downBtn.SetSelectable(false);
	upBtn.SetTrigger(&trigPrev);
	downBtn.SetTrigger(&trigNext);
	listWin.Append(&prevBtn.btn);
	listWin.Append(&nextBtn.btn);
	listWin.Append(&backBtn.btn);
	listWin.Append(&upBtn);
	listWin.Append(&downBtn);

	// Progress and error windows change the state of the whole main window,
	// and with it every button of this one: put this window's state back, with
	// one button selected. (Call with the GUI halted.)
	struct ModalFocus
	{
		static void Apply(GuiWindow &w, GuiButton &sel)
		{
			mainWindow->SetState(STATE_DISABLED);   // the screen below stays out of play
			mainWindow->ChangeFocus(&w);            // selects the topmost button (Info)...
			w.SetState(STATE_DEFAULT);              // ...so clear every selection...
			sel.SetState(STATE_SELECTED);           // ...and select only the wanted one
		}
	};

	CancelAction();
	HaltGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(&detailsWin);
	ModalFocus::Apply(detailsWin, playBtn.btn);   // Play is the button selected on arrival
	ResumeGui();

	bool play = false, done = false, inList = false;
	int page = 0, shownPage = -1, shownState = -2, lastDetState = -2;
	int prefetch = 0;   // next badge to fetch ahead of its page
	u64 waitStart = 0;

	// the achievements (if the network is already up, do not wait for a click)
	if(hashed && GCSettings.RAEnabled && GCSettings.RAUser[0] && GCSettings.RAToken[0] && NetworkStatus() == 2)
	{
		RA_BrowseOpen(hash);
		waitStart = gettime();
		HaltGui();
		ModalFocus::Apply(detailsWin, playBtn.btn);   // a network window may have come and gone
		ResumeGui();
	}

	while(!done && !ExitRequested && !ShutdownRequested)
	{
		usleep(THREAD_SLEEP);
		RA_Idle();

		int state = hashed ? RA_BrowseState() : RA_BROWSE_FAILED;
		if(state == RA_BROWSE_LOADING && diff_sec(waitStart, gettime()) >= 35)
		{
			RA_BrowseAbort(gettext("The server took too long to answer. Try again later."));
			state = RA_BROWSE_FAILED;
		}

		if(!inList)
		{
			// the details page
			if(state != lastDetState)
			{
				lastDetState = state;
				const RA_BrowseSummary *s = RA_BrowseGetSummary();
				int fill = 0;
				if(!GCSettings.RAEnabled)
					achTxt.SetText(gettext("Off (Settings > Network)"));
				else if(!hashed)
					achTxt.SetText(gettext("This file could not be identified."));
				else if(state == RA_BROWSE_NONE)
					achTxt.SetText(gettext("Press Achievements to check them."));
				else if(state == RA_BROWSE_LOADING)
					achTxt.SetText(gettext("Checking achievements..."));
				else if(state == RA_BROWSE_READY && s->total > 0)
				{
					snprintf(line, sizeof(line), gettext("%u of %u unlocked, %u of %u points"),
						(unsigned)s->unlocked, (unsigned)s->total, (unsigned)s->pointsUnlocked, (unsigned)s->pointsTotal);
					achTxt.SetText(line);
					fill = (int)((376ull * s->unlocked / s->total) & ~3ull);
				}
				else if(state == RA_BROWSE_READY)
					achTxt.SetText(gettext("No achievements for this game."));
				else
					achTxt.SetText(RA_BrowseMessage());
				barBg.SetVisible(fill > 0);
				barFill.SetVisible(fill > 0);
				if(fill > 0)
					barFill.SetSize(fill, 12);
			}

			if(infoBtn.btn.GetState() == STATE_CLICKED)
			{
				infoBtn.btn.ResetState();
				bool ok = Meta_Download();
				HaltGui();
				ModalFocus::Apply(detailsWin, playBtn.btn);
				ResumeGui();
				if(ok)
				{
					haveMeta = Meta_Lookup(crc, meta);
					snprintf(line, sizeof(line), "%s", browserList[browser.selIndex].filename);
					MetaFill::Apply(meta, haveMeta, rowDev, rowPub, rowYear, rowGenre, rowPlayers, subTxt, line);
					infoHint.SetText(haveMeta ? NULL : gettext("This game is not in the database."));
					infoBtn.txt.SetText(gettext(haveMeta ? "Update info" : "Get info"));
				}
			}
			else if(imagesBtn.btn.GetState() == STATE_CLICKED)
			{
				imagesBtn.btn.ResetState();
				bool got = DownloadImagesOfSelection();
				HaltGui();
				ModalFocus::Apply(detailsWin, playBtn.btn);
				ResumeGui();
				if(got)
				{
					coversChanged = true;
					SlotLoader::Load(imgBuffer, slotImg, slotNone, shapes);
					haveMeta = Meta_Lookup(crc, meta);   // game information may have come along
					snprintf(line, sizeof(line), "%s", browserList[browser.selIndex].filename);
					MetaFill::Apply(meta, haveMeta, rowDev, rowPub, rowYear, rowGenre, rowPlayers, subTxt, line);
					infoBtn.txt.SetText(gettext(haveMeta ? "Update info" : "Get info"));
				}
			}
			else if(achBtn.btn.GetState() == STATE_CLICKED)
			{
				achBtn.btn.ResetState();
				if(hashed && (state == RA_BROWSE_NONE || state == RA_BROWSE_FAILED))
				{
					RA_BrowseOpen(hash);
					waitStart = gettime();
				}
				page = 0;
				shownPage = -1;
				shownState = -2;
				HaltGui();
				mainWindow->Remove(&detailsWin);
				mainWindow->Append(&listWin);
				ModalFocus::Apply(listWin, backBtn.btn);
				ResumeGui();
				inList = true;
			}
			else if(playBtn.btn.GetState() == STATE_CLICKED)
			{
				play = true;
				done = true;
			}
			else if(closeBtn.btn.GetState() == STATE_CLICKED)
				done = true;
			continue;
		}

		// the achievements page
		int count = RA_BrowseCount();
		int pages = count ? (count + ACH_ROWS - 1) / ACH_ROWS : 1;

		if(prevBtn.btn.GetState() == STATE_CLICKED || upBtn.GetState() == STATE_CLICKED)
		{
			prevBtn.btn.ResetState();
			upBtn.ResetState();
			if(page > 0) page--;
		}
		else if(nextBtn.btn.GetState() == STATE_CLICKED || downBtn.GetState() == STATE_CLICKED)
		{
			nextBtn.btn.ResetState();
			downBtn.ResetState();
			if(page < pages - 1) page++;
		}
		else if(backBtn.btn.GetState() == STATE_CLICKED)
		{
			backBtn.btn.ResetState();
			HaltGui();
			mainWindow->Remove(&listWin);
			mainWindow->Append(&detailsWin);
			ModalFocus::Apply(detailsWin, achBtn.btn);
			ResumeGui();
			inList = false;
			lastDetState = -2;
			continue;
		}

		if(page != shownPage || state != shownState)
		{
			shownPage = page;
			shownState = state;
			if(state == RA_BROWSE_READY && count > 0)
			{
				const RA_BrowseSummary *s = RA_BrowseGetSummary();
				headTxt.SetText(RA_BrowseTitle()[0] ? RA_BrowseTitle() : browserList[browser.selIndex].displayname);
				snprintf(line, sizeof(line), gettext("%u of %u unlocked, %u of %u points"),
					(unsigned)s->unlocked, (unsigned)s->total, (unsigned)s->pointsUnlocked, (unsigned)s->pointsTotal);
				sumTxt.SetText(line);
				int fill = (int)((568ull * s->unlocked / (s->total ? s->total : 1)) & ~3ull);
				sumFill.SetVisible(fill > 0);
				if(fill > 0)
					sumFill.SetSize(fill, 8);
				sumBg.SetVisible(true);
				snprintf(line, sizeof(line), gettext("Page %d / %d"), page + 1, pages);
				pageTxt.SetText(line);
				statusTxt.SetText(NULL);
				for(int i = 0; i < ACH_ROWS; i++)
				{
					const RA_Ach *a = RA_BrowseGet(page * ACH_ROWS + i);
					if(a)
						achRows[i].Fill(a);
					else
						achRows[i].Clear();
				}
			}
			else
			{
				headTxt.SetText(browserList[browser.selIndex].displayname);
				pageTxt.SetText(NULL);
				sumTxt.SetText(NULL);
				sumBg.SetVisible(false);
				sumFill.SetVisible(false);
				for(int i = 0; i < ACH_ROWS; i++)
					achRows[i].Clear();
				if(state == RA_BROWSE_LOADING)
					statusTxt.SetText(gettext("Loading achievements..."));
				else if(state == RA_BROWSE_READY)
					statusTxt.SetText(gettext("No achievements for this game."));
				else
					statusTxt.SetText(hashed ? RA_BrowseMessage() : gettext("This file could not be identified."));
			}
		}

			// badges: downloaded in the background, shown as they arrive
			if(inList && state == RA_BROWSE_READY)
			{
				for(int i = 0; i < ACH_ROWS; i++)
				{
					int idx = page * ACH_ROWS + i;
					if(idx >= count || achRows[i].loadedIdx == idx)
						continue;
					char bpath[MAXPATHLEN];
					int bw, bh;
					if(RA_BrowseBadge(idx, bpath, sizeof(bpath)) && DecodePNGFromFile(bpath, &bw, &bh, achRows[i].buf, 64, 64))
					{
						HaltGui();
						achRows[i].ShowBadge(bw, bh, idx);
						ResumeGui();
					}
				}
				// the page on screen is complete: fetch the following badges, one at a time
				bool pageDone = true;
				for(int i = 0; i < ACH_ROWS; i++)
					if(page * ACH_ROWS + i < count && achRows[i].loadedIdx != page * ACH_ROWS + i)
						pageDone = false;
				if(pageDone && prefetch < count)
				{
					char pp[MAXPATHLEN];
					if(RA_BrowseBadge(prefetch, pp, sizeof(pp)))
						prefetch++;
				}
			}
	}

	HaltGui();
	mainWindow->Remove(inList ? (GuiElement *)&listWin : (GuiElement *)&detailsWin);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
	RA_BrowseClose();
	for(int k = 0; k < 3; k++)
		MEM_DEALLOC(imgBuffer[k]);
	for(int i = 0; i < ACH_ROWS; i++)
		MEM_DEALLOC(achRows[i].buf);
	return play;
}


static int MenuGameSelectionSidebar()
{
	int menu = MENU_NONE;
	int i;

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData sidebarData(sidebar_png);
	GuiImageData itemData(sidebar_item_png);
	GuiImageData itemOverData(sidebar_item_over_png);
	GuiImageData itemActiveData(sidebar_item_active_png);
	GuiImageData iconFolder(icon_folder_png);
	GuiImageData iconSettings(icon_settings_png);
	GuiImageData iconHome(icon_home_png);
	GuiImageData previewData(bg_preview_small_png);

	GuiImage sidebarImg(&sidebarData);
	sidebarImg.SetAlignment(ALIGN_LEFT, ALIGN_TOP);

	GuiTrigger trigHome;
	trigHome.SetButtonOnlyTrigger(-1, WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME, 0, WIIDRC_BUTTON_HOME);

	SidebarItem gamesItem(&itemActiveData, &itemActiveData, &iconFolder, "Games", 110, false);
	gamesItem.btn.SetClickable(false);
	gamesItem.btn.SetSelectable(false);
	SidebarItem settingsItem(&itemData, &itemOverData, &iconSettings, "Settings", 156, false);
	SidebarItem creditsItem(&itemData, &itemOverData, NULL, "Credits", 202, false);
	GuiImageData iconLayout(icon_layout_png);
	SidebarItem layoutItem(&itemData, &itemOverData, &iconLayout, "Layout", 248, false);
	SidebarItem exitItem(&itemData, &itemOverData, &iconHome, "Exit", -36, true);
	exitItem.btn.SetTrigger(&trigHome);
	SidebarItem *items[] = { &settingsItem, &creditsItem, &layoutItem, &exitItem };
	for(i=0; i < 4; i++)
	{
		items[i]->btn.SetSoundOver(&btnSoundOver);
		items[i]->btn.SetSoundClick(&btnSoundClick);
	}

	GuiWindow navWindow(screenwidth, screenheight);
	navWindow.Append(&sidebarImg);
	navWindow.Append(&gamesItem.btn);
	navWindow.Append(&settingsItem.btn);
	navWindow.Append(&creditsItem.btn);
	navWindow.Append(&layoutItem.btn);
	navWindow.Append(&exitItem.btn);

	GuiText titleTxt("Choose Game", 26, colText);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(180, 36);
	titleTxt.SetMaxWidth(300);

	NetIcon netIcon;
	netIcon.img.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	netIcon.img.SetPosition(-30, 40);

	GuiText hintTxt("A: Open     Minus: Change preview     Plus: Download", 16, colMuted);
	hintTxt.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	hintTxt.SetPosition(180, -44);

	GuiText countTxt(NULL, 16, colMuted);
	countTxt.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	countTxt.SetPosition(-24, -44);

	GuiFileBrowser gameBrowser(330, 268);
	gameBrowser.SetPosition(172, 90);
	ResetBrowser();

	GuiTrigger trigPlusMinus;
	trigPlusMinus.SetButtonOnlyTrigger(-1, WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS, PAD_TRIGGER_Z, WIIDRC_BUTTON_MINUS);

	GuiImage bgPreview(&previewData);
	// behind a cover or screenshot: a container shaped like it (tall, square,
	// wide), without the console picture
	GuiImageData previewShapeData[3] = { GuiImageData(bg_preview_small_empty_png),
		GuiImageData(bg_preview_small_square_png), GuiImageData(bg_preview_small_wide_png) };
	GuiImage previewShape[3] = { GuiImage(&previewShapeData[0]), GuiImage(&previewShapeData[1]), GuiImage(&previewShapeData[2]) };
	const float previewFit[3][2] = { { 116, 252 }, { 116, 116 }, { 116, 88 } };   // image area in each
	for(int s = 0; s < 3; s++)
		previewShape[s].SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiButton bgPreviewBtn(bgPreview.GetWidth(), bgPreview.GetHeight());
	bgPreviewBtn.SetImage(&bgPreview);
	bgPreviewBtn.SetPosition(496, 90);
	bgPreviewBtn.SetTrigger(&trigPlusMinus);
	GuiTrigger trigCovers;   // Plus: download covers
	trigCovers.SetButtonOnlyTrigger(-1, WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS, PAD_BUTTON_Y, WIIDRC_BUTTON_PLUS);
	GuiButton coversBtn(1, 1);
	coversBtn.SetTrigger(&trigCovers);
	coversBtn.SetSelectable(false);
	int previousPreviewImg = GCSettings.PreviewImage;

	GuiImage preview;
	preview.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	preview.SetPosition(496 + 64 - screenwidth/2, 90 + 134 - screenheight/2);
	u8* imgBuffer = MEM_ALLOC(640 * 480 * 4);
	int previousBrowserIndex = -1;
	char imagePath[MAXJOLIET + 1];
	char count[32];

	HaltGui();
	bgTopImg->SetVisible(false);
	bgBottomImg->SetVisible(false);
	btnLogo->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	btnLogo->SetPosition(16, 24);
	mainWindow->Append(&titleTxt);
	mainWindow->Append(&netIcon.img);
	mainWindow->Append(&hintTxt);
	mainWindow->Append(&countTxt);
	mainWindow->Append(&gameBrowser);
	mainWindow->Append(&bgPreviewBtn);
	mainWindow->Append(&coversBtn);
	mainWindow->Append(&preview);
	// last, like the classic button window: its "disabled" shading then covers
	// the whole screen; the logo goes on top of the sidebar
	mainWindow->Append(&navWindow);
	mainWindow->Remove(btnLogo);
	mainWindow->Append(btnLogo);
	ResumeGui();

	selectLoadedFile = 1;
	OpenGameList();

	gameBrowser.ResetState();
	gameBrowser.fileList[0]->SetState(STATE_SELECTED);
	gameBrowser.TriggerUpdate();
	titleTxt.SetText(inSz ? szname : "Choose Game");

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);
		netIcon.Update(gettime());

		if(selectLoadedFile == 2)
		{
			selectLoadedFile = 0;
			mainWindow->ChangeFocus(&gameBrowser);
			gameBrowser.TriggerUpdate();
		}

		for(i=0; i < FILE_PAGESIZE; i++)
		{
			if(gameBrowser.fileList[i]->GetState() == STATE_CLICKED)
			{
				gameBrowser.fileList[i]->ResetState();
				int r = OpenBrowserSelection();
				if(detailsCoversChanged)
				{
					detailsCoversChanged = false;
					previousBrowserIndex = -1;   // reload the preview
				}
				if(r == BROWSER_FOLDER_CHANGED)
				{
					gameBrowser.ResetState();
					gameBrowser.fileList[0]->SetState(STATE_SELECTED);
					gameBrowser.TriggerUpdate();
					previousBrowserIndex = -1;
					titleTxt.SetText(inSz ? szname : "Choose Game");
					ResumeGui();
				}
				else if(r != MENU_NONE)
				{
					menu = r;
					break;
				}
			}
		}

		if(previousBrowserIndex != browser.selIndex || previousPreviewImg != GCSettings.PreviewImage)
		{
			previousBrowserIndex = browser.selIndex;
			previousPreviewImg = GCSettings.PreviewImage;
			snprintf(imagePath, MAXJOLIET, "%s%s/%s.png", pathPrefix[GCSettings.LoadMethod], getImageFolder(), browserList[browser.selIndex].displayname);

			int width, height;
			if(DecodePNGFromFile(imagePath, &width, &height, imgBuffer, 640, 480))
			{
				int shape = ImageShape(width, height);
				preview.SetImage(imgBuffer, width, height);
				preview.SetScale( MIN(previewFit[shape][0] / width, previewFit[shape][1] / height) );
				bgPreviewBtn.SetImage(&previewShape[shape]);
			}
			else
			{
				preview.SetImage(NULL, 0, 0);
				bgPreviewBtn.SetImage(&bgPreview);
			}

			snprintf(count, sizeof(count), "%d / %d", browser.selIndex + 1, browser.numEntries);
			countTxt.SetText(browser.numEntries > 0 ? count : NULL);
		}

		if(settingsItem.btn.GetState() == STATE_CLICKED)
			menu = MENU_SETTINGS;
		else if(exitItem.btn.GetState() == STATE_CLICKED)
			ExitRequested = 1;
		else if(creditsItem.btn.GetState() == STATE_CLICKED)
		{
			creditsItem.btn.ResetState();
			showCredits = true;
		}
		else if(layoutItem.btn.GetState() == STATE_CLICKED)
			menu = CycleLayout();
		else if(bgPreviewBtn.GetState() == STATE_CLICKED)
		{
			GCSettings.PreviewImage = (GCSettings.PreviewImage + 1) % 3;
			bgPreviewBtn.ResetState();
		}
		else if(coversBtn.GetState() == STATE_CLICKED)
		{
			coversBtn.ResetState();
			if(CoverDownloadPrompt())
				previousBrowserIndex = -1;   // reload the preview
		}

	}

	HaltParseThread();
	HaltGui();
	ResetBrowser();
	mainWindow->Remove(&navWindow);
	mainWindow->Remove(&titleTxt);
	mainWindow->Remove(&netIcon.img);
	mainWindow->Remove(&hintTxt);
	mainWindow->Remove(&countTxt);
	mainWindow->Remove(&gameBrowser);
	mainWindow->Remove(&bgPreviewBtn);
	mainWindow->Remove(&coversBtn);
	mainWindow->Remove(&preview);
	RestoreDefaultChrome();
	MEM_DEALLOC(imgBuffer);
	return menu;
}

// A round shortcut button of the Console layout, with its name underneath.
struct RoundButton
{
	GuiImage img, imgOver, icon;
	GuiText label;
	GuiButton btn;

	RoundButton(GuiImageData *bg, GuiImageData *bgOver, GuiImageData *iconData, const char *text, int x)
		: img(bg), imgOver(bgOver), icon(iconData), label(text, 16, colMuted), btn(bg->GetWidth(), bg->GetHeight())
	{
		btn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
		btn.SetPosition(x, -40);
		btn.SetImage(&img);
		btn.SetImageOver(&imgOver);
		icon.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
		icon.SetScale(1.4f);
		btn.SetIcon(&icon);
		label.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
		label.SetPosition(0, 24);
		btn.SetLabel(&label);
		btn.SetTrigger(trigA);
		btn.SetTrigger(trig2);
		btn.SetEffectGrow();
	}
};

#define COVER_SLOTS (COVER_PAGESIZE + 1)

static int MenuGameSelectionConsole()
{
	int menu = MENU_NONE;
	int i;

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData roundData(button_round_png);
	GuiImageData roundOverData(button_round_over_png);
	GuiImageData iconSettings(icon_settings_png);
	GuiImageData iconHome(icon_home_png);
	GuiImageData iconFolder(icon_folder_png);

	GuiTrigger trigHome;
	trigHome.SetButtonOnlyTrigger(-1, WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME, 0, WIIDRC_BUTTON_HOME);

	GuiText clockTxt(NULL, 22, colText);
	clockTxt.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	clockTxt.SetPosition(-44, 38);

	NetIcon netIcon;
	netIcon.img.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	netIcon.img.SetPosition(-116, 36);

	GuiText sectionTxt("Choose Game", 18, colMuted);
	sectionTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	sectionTxt.SetPosition(44, 92);
	sectionTxt.SetMaxWidth(400);

	GuiText countTxt(NULL, 18, colMuted);
	countTxt.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	countTxt.SetPosition(-44, 92);

	GuiCoverBrowser coverBrowser(608, 212);
	coverBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	coverBrowser.SetPosition(0, 112);
	ResetBrowser();

	GuiText nameTxt(NULL, 24, colText);
	nameTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	nameTxt.SetPosition(0, 330);   // centred between the cards and the round buttons
	nameTxt.SetMaxWidth(560);

	GuiImageData iconLayout(icon_layout_png);
	RoundButton gamesBtn(&roundData, &roundOverData, &iconFolder, "Folder up", -165);
	RoundButton settingsBtn(&roundData, &roundOverData, &iconSettings, "Settings", -55);
	RoundButton layoutBtn(&roundData, &roundOverData, &iconLayout, "Layout", 55);
	RoundButton exitBtn(&roundData, &roundOverData, &iconHome, "Exit", 165);
	exitBtn.btn.SetTrigger(&trigHome);
	RoundButton *round[] = { &gamesBtn, &settingsBtn, &layoutBtn, &exitBtn };
	for(i=0; i < 4; i++)
	{
		round[i]->btn.SetSoundOver(&btnSoundOver);
		round[i]->btn.SetSoundClick(&btnSoundClick);
	}

	GuiWindow buttonWindow(screenwidth, screenheight);
	for(i=0; i < 4; i++)
		buttonWindow.Append(&round[i]->btn);
	GuiTrigger trigCovers;   // Plus: download covers
	trigCovers.SetButtonOnlyTrigger(-1, WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS, PAD_BUTTON_Y, WIIDRC_BUTTON_PLUS);
	GuiButton coversBtn(1, 1);
	coversBtn.SetTrigger(&trigCovers);
	coversBtn.SetSelectable(false);
	buttonWindow.Append(&coversBtn);

	// decoded covers, reused while they stay on screen
	u8 *slotBuf[COVER_SLOTS];
	int slotIdx[COVER_SLOTS], slotW[COVER_SLOTS], slotH[COVER_SLOTS];
	for(i=0; i < COVER_SLOTS; i++)
	{
		slotBuf[i] = MEM_ALLOC(640 * 480 * 4);
		slotIdx[i] = -1;
	}
	char imagePath[MAXJOLIET + 1];
	char count[32];
	char clock[8] = "";
	u64 clockTicks = 0;
	int previousBrowserIndex = -1;
	int previousPreviewImg = GCSettings.PreviewImage;

	HaltGui();
	bgBottomImg->SetVisible(false);
	btnLogo->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	btnLogo->SetPosition(30, 24);
	mainWindow->Append(&clockTxt);
	mainWindow->Append(&netIcon.img);
	mainWindow->Append(&sectionTxt);
	mainWindow->Append(&countTxt);
	mainWindow->Append(&coverBrowser);
	mainWindow->Append(&nameTxt);
	mainWindow->Append(&buttonWindow);
	ResumeGui();

	selectLoadedFile = 1;
	OpenGameList();

	coverBrowser.ResetState();
	coverBrowser.coverList[0]->SetState(STATE_SELECTED);
	coverBrowser.TriggerUpdate();
	sectionTxt.SetText(inSz ? szname : "Choose Game");

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		if(selectLoadedFile == 2)
		{
			selectLoadedFile = 0;
			mainWindow->ChangeFocus(&coverBrowser);
			coverBrowser.TriggerUpdate();
		}

		for(i=0; i < COVER_PAGESIZE; i++)
		{
			if(coverBrowser.coverList[i]->GetState() == STATE_CLICKED)
			{
				coverBrowser.coverList[i]->ResetState();
				int r = OpenBrowserSelection();
				if(detailsCoversChanged)
				{
					detailsCoversChanged = false;
					for(int s=0; s < COVER_SLOTS; s++)
						slotIdx[s] = -1;   // decode the new covers
					coverBrowser.TriggerUpdate();
				}
				if(r == BROWSER_FOLDER_CHANGED)
				{
					coverBrowser.ResetState();
					coverBrowser.coverList[0]->SetState(STATE_SELECTED);
					coverBrowser.TriggerUpdate();
					for(int s=0; s < COVER_SLOTS; s++)
						slotIdx[s] = -1;
					previousBrowserIndex = -1;
					sectionTxt.SetText(inSz ? szname : "Choose Game");
					ResumeGui();
				}
				else if(r != MENU_NONE)
				{
					menu = r;
					break;
				}
			}
		}
		if(menu != MENU_NONE)
			break;

		if(previousPreviewImg != GCSettings.PreviewImage)
		{
			previousPreviewImg = GCSettings.PreviewImage;
			for(int s=0; s < COVER_SLOTS; s++)
				slotIdx[s] = -1;
		}

		// one cover per pass, so the menu stays responsive
		for(i=0; i < COVER_PAGESIZE; i++)
		{
			int idx = coverBrowser.NeedsCover(i);
			if(idx < 0)
				continue;

			int s;
			for(s=0; s < COVER_SLOTS && slotIdx[s] != idx; s++);
			if(s < COVER_SLOTS)
			{
				coverBrowser.SetCover(i, idx, slotBuf[s], slotW[s], slotH[s]);
				continue;
			}
			if(browserList[idx].isdir || browserList[idx].icon != ICON_NONE)
			{
				coverBrowser.SetCover(i, idx, NULL, 0, 0);
				continue;
			}
			// a slot whose cover is not on screen
			for(s=0; s < COVER_SLOTS; s++)
				if(slotIdx[s] < browser.pageIndex || slotIdx[s] >= browser.pageIndex + COVER_PAGESIZE)
					break;
			if(s == COVER_SLOTS || !slotBuf[s])
			{
				coverBrowser.SetCover(i, idx, NULL, 0, 0);
				break;
			}
			snprintf(imagePath, MAXJOLIET, "%s%s/%s.png", pathPrefix[GCSettings.LoadMethod], getImageFolder(), browserList[idx].displayname);
			if(DecodePNGFromFile(imagePath, &slotW[s], &slotH[s], slotBuf[s], 640, 480))
			{
				slotIdx[s] = idx;
				coverBrowser.SetCover(i, idx, slotBuf[s], slotW[s], slotH[s]);
			}
			else
			{
				slotIdx[s] = -1;
				coverBrowser.SetCover(i, idx, NULL, 0, 0);
			}
			break;
		}

		if(previousBrowserIndex != browser.selIndex && browser.numEntries > 0)
		{
			previousBrowserIndex = browser.selIndex;
			nameTxt.SetText(browserList[browser.selIndex].displayname);
			snprintf(count, sizeof(count), "%d / %d", browser.selIndex + 1, browser.numEntries);
			countTxt.SetText(count);
		}

		// The clock is read at most once a second: time() reads the RTC chip
		// over EXI, too slow for every pass of this loop.
		u64 nowTicks = gettime();
		if(clock[0] == 0 || diff_usec(clockTicks, nowTicks) >= 1000000)
		{
			clockTicks = nowTicks;
			time_t now = time(NULL);
			char newClock[8];
			strftime(newClock, sizeof(newClock), "%H:%M", localtime(&now));
			if(strcmp(newClock, clock))
			{
				strcpy(clock, newClock);
				clockTxt.SetText(clock);
			}
		}

		netIcon.Update(nowTicks);

		if(coversBtn.GetState() == STATE_CLICKED)
		{
			coversBtn.ResetState();
			if(CoverDownloadPrompt())
			{
				for(int s=0; s < COVER_SLOTS; s++)
					slotIdx[s] = -1;   // decode the new covers
				coverBrowser.TriggerUpdate();
			}
		}


		if(settingsBtn.btn.GetState() == STATE_CLICKED)
			menu = MENU_SETTINGS;
		else if(layoutBtn.btn.GetState() == STATE_CLICKED)
			menu = CycleLayout();
		else if(exitBtn.btn.GetState() == STATE_CLICKED)
			ExitRequested = 1;
		else if(gamesBtn.btn.GetState() == STATE_CLICKED)
		{
			gamesBtn.btn.ResetState();
			// "Folder up": open the first entry when it is the parent folder
			if(browser.numEntries > 0 && browserList[0].isdir && strcmp(browserList[0].filename, "..") == 0)
			{
				browser.selIndex = 0;
				int r = OpenBrowserSelection();
				if(r == BROWSER_FOLDER_CHANGED)
				{
					coverBrowser.ResetState();
					coverBrowser.coverList[0]->SetState(STATE_SELECTED);
					coverBrowser.TriggerUpdate();
					for(int s=0; s < COVER_SLOTS; s++)
						slotIdx[s] = -1;
					previousBrowserIndex = -1;
					sectionTxt.SetText(inSz ? szname : "Choose Game");
					ResumeGui();
				}
				else if(r != MENU_NONE)
					menu = r;
			}
		}
	}

	HaltParseThread();
	HaltGui();
	ResetBrowser();
	mainWindow->Remove(&clockTxt);
	mainWindow->Remove(&netIcon.img);
	mainWindow->Remove(&sectionTxt);
	mainWindow->Remove(&countTxt);
	mainWindow->Remove(&coverBrowser);
	mainWindow->Remove(&nameTxt);
	mainWindow->Remove(&buttonWindow);
	RestoreDefaultChrome();
	for(i=0; i < COVER_SLOTS; i++)
		if(slotBuf[i])
			MEM_DEALLOC(slotBuf[i]);
	return menu;
}

static int MenuGameSelectionClassic();

static int MenuGameSelection()
{
	if(GCSettings.MenuLayout == MENU_LAYOUT_CONSOLE)
		return MenuGameSelectionConsole();
	if(GCSettings.MenuLayout == MENU_LAYOUT_CLASSIC)
		return MenuGameSelectionClassic();
	return MenuGameSelectionSidebar();
}

static int MenuGameSelectionClassic()
{
	int menu = MENU_NONE;
	bool res;
	int i;

	GuiText titleTxt("Choose Game", 22, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	NetIcon netIcon;
	netIcon.img.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	netIcon.img.SetPosition(-(50 + btnLogo->GetWidth() + 14), 30);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData iconHome(icon_home_png);
	GuiImageData iconSettings(icon_settings_png);
	// three buttons at the bottom: Settings, Layout, Exit
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData btnShort(button_short_png);
	GuiImageData btnShortOver(button_short_over_png);
	GuiImageData iconLayout(icon_layout_png);
	GuiImageData bgPreviewImg(bg_preview_png);

	GuiTrigger trigHome;
	trigHome.SetButtonOnlyTrigger(-1, WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME, 0, WIIDRC_BUTTON_HOME);

	GuiText settingsBtnTxt("Settings", 22, (GXColor){0, 0, 0, 255});
	GuiImage settingsBtnIcon(&iconSettings);
	settingsBtnIcon.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	settingsBtnIcon.SetPosition(14,0);
	GuiImage settingsBtnImg(&btnOutline);
	GuiImage settingsBtnImgOver(&btnOutlineOver);
	GuiButton settingsBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	settingsBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	settingsBtn.SetPosition(34, -35);
	settingsBtn.SetLabel(&settingsBtnTxt);
	settingsBtn.SetIcon(&settingsBtnIcon);
	settingsBtn.SetImage(&settingsBtnImg);
	settingsBtn.SetImageOver(&settingsBtnImgOver);
	settingsBtn.SetSoundOver(&btnSoundOver);
	settingsBtn.SetSoundClick(&btnSoundClick);
	settingsBtn.SetTrigger(trigA);
	settingsBtn.SetTrigger(trig2);
	settingsBtn.SetEffectGrow();

	GuiText exitBtnTxt("Exit", 22, (GXColor){0, 0, 0, 255});
	GuiImage exitBtnIcon(&iconHome);
	exitBtnIcon.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	exitBtnIcon.SetPosition(14,0);
	GuiImage exitBtnImg(&btnOutline);
	GuiImage exitBtnImgOver(&btnOutlineOver);
	GuiButton exitBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	exitBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	exitBtn.SetPosition(-34, -35);
	exitBtn.SetLabel(&exitBtnTxt);
	exitBtn.SetIcon(&exitBtnIcon);
	exitBtn.SetImage(&exitBtnImg);
	exitBtn.SetImageOver(&exitBtnImgOver);
	exitBtn.SetSoundOver(&btnSoundOver);
	exitBtn.SetSoundClick(&btnSoundClick);
	exitBtn.SetTrigger(trigA);
	exitBtn.SetTrigger(trig2);
	exitBtn.SetTrigger(&trigHome);
	exitBtn.SetEffectGrow();

	GuiText layoutBtnTxt("Layout", 22, (GXColor){0, 0, 0, 255});
	GuiImage layoutBtnIcon(&iconLayout);
	layoutBtnIcon.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	layoutBtnIcon.SetPosition(14,0);
	GuiImage layoutBtnImg(&btnShort);
	GuiImage layoutBtnImgOver(&btnShortOver);
	GuiButton layoutBtn(btnShort.GetWidth(), btnShort.GetHeight());
	layoutBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	layoutBtn.SetPosition(0, -35);
	layoutBtn.SetLabel(&layoutBtnTxt);
	layoutBtn.SetIcon(&layoutBtnIcon);
	layoutBtn.SetImage(&layoutBtnImg);
	layoutBtn.SetImageOver(&layoutBtnImgOver);
	layoutBtn.SetSoundOver(&btnSoundOver);
	layoutBtn.SetSoundClick(&btnSoundClick);
	layoutBtn.SetTrigger(trigA);
	layoutBtn.SetTrigger(trig2);
	layoutBtn.SetEffectGrow();

	GuiWindow buttonWindow(screenwidth, screenheight);
	buttonWindow.Append(&settingsBtn);
	buttonWindow.Append(&layoutBtn);
	buttonWindow.Append(&exitBtn);

	GuiFileBrowser gameBrowser(330, 268);
	gameBrowser.SetPosition(20, 98);
	ResetBrowser();

	GuiTrigger trigPlusMinus;
	trigPlusMinus.SetButtonOnlyTrigger(-1, WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS, PAD_TRIGGER_Z, WIIDRC_BUTTON_MINUS);

	GuiImage bgPreview(&bgPreviewImg);
	// behind a cover or screenshot: a container shaped like it (tall, square,
	// wide), without the console picture
	GuiImageData previewShapeData[3] = { GuiImageData(bg_preview_tall_png),
		GuiImageData(bg_preview_square_png), GuiImageData(bg_preview_wide_png) };
	GuiImage previewShape[3] = { GuiImage(&previewShapeData[0]), GuiImage(&previewShapeData[1]), GuiImage(&previewShapeData[2]) };
	const float previewFit[3][2] = { { 168, 252 }, { 226, 226 }, { 239, 176 } };   // image area in each
	for(int s = 0; s < 3; s++)
		previewShape[s].SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiButton bgPreviewBtn(bgPreview.GetWidth(), bgPreview.GetHeight());
	bgPreviewBtn.SetImage(&bgPreview);
	bgPreviewBtn.SetPosition(365, 98);
	bgPreviewBtn.SetTrigger(&trigPlusMinus);
	GuiTrigger trigCovers;   // Plus: download covers
	trigCovers.SetButtonOnlyTrigger(-1, WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS, PAD_BUTTON_Y, WIIDRC_BUTTON_PLUS);
	GuiButton coversBtn(1, 1);
	coversBtn.SetTrigger(&trigCovers);
	coversBtn.SetSelectable(false);
	int previousPreviewImg = GCSettings.PreviewImage;

	GuiImage preview;
	preview.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	preview.SetPosition(174, -8);
	u8* imgBuffer = MEM_ALLOC(640 * 480 * 4);
	int  previousBrowserIndex = -1;
	char imagePath[MAXJOLIET + 1];

	HaltGui();
	btnLogo->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	btnLogo->SetPosition(-50, 24);
	mainWindow->Append(&titleTxt);
	mainWindow->Append(&netIcon.img);
	mainWindow->Append(&gameBrowser);
	mainWindow->Append(&buttonWindow);
	mainWindow->Append(&bgPreviewBtn);
	mainWindow->Append(&coversBtn);
	mainWindow->Append(&preview);
	ResumeGui();

	// populate initial directory listing
	selectLoadedFile = 1;
	OpenGameList();

	gameBrowser.ResetState();
	gameBrowser.fileList[0]->SetState(STATE_SELECTED);
	gameBrowser.TriggerUpdate();
	titleTxt.SetText(inSz ? szname : "Choose Game");

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);
		netIcon.Update(gettime());
		
		if(selectLoadedFile == 2)
		{
			selectLoadedFile = 0;
			mainWindow->ChangeFocus(&gameBrowser);
			gameBrowser.TriggerUpdate();
		}

		// update gameWindow based on arrow buttons
		// set MENU_EXIT if A button pressed on a game
		for(i=0; i < FILE_PAGESIZE; i++)
		{
			if(gameBrowser.fileList[i]->GetState() == STATE_CLICKED)
			{
				gameBrowser.fileList[i]->ResetState();
				
				// check corresponding browser entry
				if(browserList[browser.selIndex].isdir || IsSz())
				{	
					HaltGui();
					res = BrowserChangeFolder();
					if(res)
					{
						gameBrowser.ResetState();
						gameBrowser.fileList[0]->SetState(STATE_SELECTED);
						gameBrowser.TriggerUpdate();
						previousBrowserIndex = -1;			
					}
					else
					{
						menu = MENU_GAMESELECTION;
						break;
					}
										
					titleTxt.SetText(inSz ? szname : "Choose Game");
					
					ResumeGui();
				}
				else if(ProceedToLoad())
				{
					mainWindow->SetState(STATE_DISABLED);
					SavePrefs(SILENT);
					if(BrowserLoadFile())
						menu = MENU_EXIT;
					else
						mainWindow->SetState(STATE_DEFAULT);
				}
				else if(detailsCoversChanged)
				{
					detailsCoversChanged = false;
					previousBrowserIndex = -1;   // reload the preview
				}
			}
		}

		//update gamelist image
		if(previousBrowserIndex != browser.selIndex || previousPreviewImg != GCSettings.PreviewImage)
		{
			previousBrowserIndex = browser.selIndex;
			previousPreviewImg = GCSettings.PreviewImage;
			snprintf(imagePath, MAXJOLIET, "%s%s/%s.png", pathPrefix[GCSettings.LoadMethod], getImageFolder(), browserList[browser.selIndex].displayname);

			int width, height;
			if(DecodePNGFromFile(imagePath, &width, &height, imgBuffer, 640, 480))
			{
				int shape = ImageShape(width, height);
				preview.SetImage(imgBuffer, width, height);
				preview.SetScale( MIN(previewFit[shape][0] / width, previewFit[shape][1] / height) );
				bgPreviewBtn.SetImage(&previewShape[shape]);
			}
			else
			{
				preview.SetImage(NULL, 0, 0);
				bgPreviewBtn.SetImage(&bgPreview);
			}
		}

		if(settingsBtn.GetState() == STATE_CLICKED)
			menu = MENU_SETTINGS;
		else if(layoutBtn.GetState() == STATE_CLICKED)
			menu = CycleLayout();
		else if(exitBtn.GetState() == STATE_CLICKED)
			ExitRequested = 1;
		else if(bgPreviewBtn.GetState() == STATE_CLICKED)
		{
			GCSettings.PreviewImage = (GCSettings.PreviewImage + 1) % 3;
			bgPreviewBtn.ResetState();
		}
		else if(coversBtn.GetState() == STATE_CLICKED)
		{
			coversBtn.ResetState();
			if(CoverDownloadPrompt())
				previousBrowserIndex = -1;   // reload the preview
		}

	}

	HaltParseThread(); // halt parsing
	HaltGui();
	ResetBrowser();
	mainWindow->Remove(&titleTxt);
	mainWindow->Remove(&netIcon.img);
	mainWindow->Remove(&buttonWindow);
	mainWindow->Remove(&gameBrowser);
	mainWindow->Remove(&bgPreviewBtn);
	mainWindow->Remove(&coversBtn);
	mainWindow->Remove(&preview);
	MEM_DEALLOC(imgBuffer);
	return menu;
}

/****************************************************************************
 * ControllerWindowUpdate
 *
 * Callback for controller window. Responds to clicks on window elements.
 ***************************************************************************/
static void ControllerWindowUpdate(void * ptr, int dir)
{
	GuiButton * b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		GCSettings.Controller += dir;

		if(GCSettings.Controller > CTRL_PAD4)
			GCSettings.Controller = CTRL_SCOPE;
		if(GCSettings.Controller < CTRL_SCOPE)
			GCSettings.Controller = CTRL_PAD4;

		settingText->SetText(ctrlName[GCSettings.Controller]);
		b->ResetState();
	}
}

/****************************************************************************
 * ControllerWindowLeftClick / ControllerWindowRightsClick
 *
 * Callbacks for controller window arrows. Responds arrow clicks.
 ***************************************************************************/
static void ControllerWindowLeftClick(void * ptr) { ControllerWindowUpdate(ptr, -1); }
static void ControllerWindowRightClick(void * ptr) { ControllerWindowUpdate(ptr, +1); }

/****************************************************************************
 * ControllerWindow
 *
 * Opens a window to allow the user to select the controller to be used.
 ***************************************************************************/
static void ControllerWindow()
{
	GuiWindow * w = new GuiWindow(300,250);
	w->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	w->SetPosition(0, -10);

	GuiTrigger trigLeft;
	trigLeft.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_LEFT | WPAD_CLASSIC_BUTTON_LEFT, PAD_BUTTON_LEFT, WIIDRC_BUTTON_LEFT);

	GuiTrigger trigRight;
	trigRight.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT, PAD_BUTTON_RIGHT, WIIDRC_BUTTON_RIGHT);

	GuiImageData arrowLeft(button_arrow_left_png);
	GuiImage arrowLeftImg(&arrowLeft);
	GuiImageData arrowLeftOver(button_arrow_left_over_png);
	GuiImage arrowLeftOverImg(&arrowLeftOver);
	GuiButton arrowLeftBtn(arrowLeft.GetWidth(), arrowLeft.GetHeight());
	arrowLeftBtn.SetImage(&arrowLeftImg);
	arrowLeftBtn.SetImageOver(&arrowLeftOverImg);
	arrowLeftBtn.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	arrowLeftBtn.SetTrigger(trigA);
	arrowLeftBtn.SetTrigger(trig2);
	arrowLeftBtn.SetTrigger(&trigLeft);
	arrowLeftBtn.SetSelectable(false);
	arrowLeftBtn.SetUpdateCallback(ControllerWindowLeftClick);

	GuiImageData arrowRight(button_arrow_right_png);
	GuiImage arrowRightImg(&arrowRight);
	GuiImageData arrowRightOver(button_arrow_right_over_png);
	GuiImage arrowRightOverImg(&arrowRightOver);
	GuiButton arrowRightBtn(arrowRight.GetWidth(), arrowRight.GetHeight());
	arrowRightBtn.SetImage(&arrowRightImg);
	arrowRightBtn.SetImageOver(&arrowRightOverImg);
	arrowRightBtn.SetAlignment(ALIGN_RIGHT, ALIGN_MIDDLE);
	arrowRightBtn.SetTrigger(trigA);
	arrowRightBtn.SetTrigger(trig2);
	arrowRightBtn.SetTrigger(&trigRight);
	arrowRightBtn.SetSelectable(false);
	arrowRightBtn.SetUpdateCallback(ControllerWindowRightClick);

	settingText = new GuiText(ctrlName[GCSettings.Controller], 22, (GXColor){0, 0, 0, 255});

	int currentController = GCSettings.Controller;

	w->Append(&arrowLeftBtn);
	w->Append(&arrowRightBtn);
	w->Append(settingText);

	if(!SettingWindow("Controller",w))
		GCSettings.Controller = currentController; // undo changes

	delete(w);
	delete(settingText);
}

#ifdef HW_RVL
static int playerMappingChan = 0;

static void PlayerMappingWindowUpdate(void * ptr, int dir)
{
	GuiButton * b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		playerMapping[playerMappingChan] += dir;

		if(playerMapping[playerMappingChan] > 3)
			playerMapping[playerMappingChan] = 0;
		if(playerMapping[playerMappingChan] < 0)
			playerMapping[playerMappingChan] = 3;

		char playerNumber[20];
		sprintf(playerNumber, "Player %d", playerMapping[playerMappingChan]+1);

		settingText->SetText(playerNumber);
		b->ResetState();
	}
}

static void PlayerMappingWindowLeftClick(void * ptr) { PlayerMappingWindowUpdate(ptr, -1); }
static void PlayerMappingWindowRightClick(void * ptr) { PlayerMappingWindowUpdate(ptr, +1); }

static void PlayerMappingWindow(int chan)
{
	playerMappingChan = chan;

	GuiWindow * w = new GuiWindow(300,250);
	w->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

	GuiTrigger trigLeft;
	trigLeft.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_LEFT | WPAD_CLASSIC_BUTTON_LEFT, PAD_BUTTON_LEFT, WIIDRC_BUTTON_LEFT);

	GuiTrigger trigRight;
	trigRight.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT, PAD_BUTTON_RIGHT, WIIDRC_BUTTON_RIGHT);

	GuiImageData arrowLeft(button_arrow_left_png);
	GuiImage arrowLeftImg(&arrowLeft);
	GuiImageData arrowLeftOver(button_arrow_left_over_png);
	GuiImage arrowLeftOverImg(&arrowLeftOver);
	GuiButton arrowLeftBtn(arrowLeft.GetWidth(), arrowLeft.GetHeight());
	arrowLeftBtn.SetImage(&arrowLeftImg);
	arrowLeftBtn.SetImageOver(&arrowLeftOverImg);
	arrowLeftBtn.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	arrowLeftBtn.SetTrigger(trigA);
	arrowLeftBtn.SetTrigger(trig2);
	arrowLeftBtn.SetTrigger(&trigLeft);
	arrowLeftBtn.SetSelectable(false);
	arrowLeftBtn.SetUpdateCallback(PlayerMappingWindowLeftClick);

	GuiImageData arrowRight(button_arrow_right_png);
	GuiImage arrowRightImg(&arrowRight);
	GuiImageData arrowRightOver(button_arrow_right_over_png);
	GuiImage arrowRightOverImg(&arrowRightOver);
	GuiButton arrowRightBtn(arrowRight.GetWidth(), arrowRight.GetHeight());
	arrowRightBtn.SetImage(&arrowRightImg);
	arrowRightBtn.SetImageOver(&arrowRightOverImg);
	arrowRightBtn.SetAlignment(ALIGN_RIGHT, ALIGN_MIDDLE);
	arrowRightBtn.SetTrigger(trigA);
	arrowRightBtn.SetTrigger(trig2);
	arrowRightBtn.SetTrigger(&trigRight);
	arrowRightBtn.SetSelectable(false);
	arrowRightBtn.SetUpdateCallback(PlayerMappingWindowRightClick);

	char playerNumber[20];
	sprintf(playerNumber, "Player %d", playerMapping[playerMappingChan]+1);

	settingText = new GuiText(playerNumber, 22, (GXColor){0, 0, 0, 255});

	w->Append(&arrowLeftBtn);
	w->Append(&arrowRightBtn);
	w->Append(settingText);

	char title[50];
	sprintf(title, "Player Mapping - Controller %d", chan+1);

	int previousPlayerMapping = playerMapping[playerMappingChan];

	if(!SettingWindow(title,w))
		playerMapping[playerMappingChan] = previousPlayerMapping; // undo changes

	delete(w);
	delete(settingText);
}
#endif

/****************************************************************************
 * MenuGame
 *
 * Menu displayed when returning to the menu from in-game.
 ***************************************************************************/
static int MenuGame()
{
	int menu = MENU_NONE;
	char filepath[1024];

	GuiText titleTxt((char *)Memory.ROMFilename, 22, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,40);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);

	char memInfo[128];
	memset(&memInfo[0], 0, 128);
#ifdef USE_VM
	sprintf(&memInfo[0], "Memory Free: RAM %.2fMB VM %.2fMB"
						,((float)((u32)SYS_GetArena1Hi()-(u32)SYS_GetArena1Lo())/1024/1024)
						,((float)(vm_size_free())/1024/1024));
#else
#ifdef HW_RVL
	sprintf(&memInfo[0], "Memory Free: MEM1 %.2fMB MEM2 %.2fMB"
						,((float)((u32)SYS_GetArena1Hi()-(u32)SYS_GetArena1Lo())/1024/1024)
						,((float)((u32)SYS_GetArena2Hi()-(u32)SYS_GetArena2Lo())/1024/1024));
#else
	sprintf(&memInfo[0], "Memory Free: RAM %.2fMB"
						,((float)((u32)SYS_GetArena1Hi()-(u32)SYS_GetArena1Lo())/1024/1024));
#endif
#endif
	GuiText memTxt(memInfo, 18, (GXColor){43, 47, 54, 255});
	memTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	memTxt.SetPosition(50,70);

	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData btnCloseOutline(button_small_png);
	GuiImageData btnCloseOutlineOver(button_small_over_png);
	GuiImageData btnLargeOutline(button_large_png);
	GuiImageData btnLargeOutlineOver(button_large_over_png);
	GuiImageData iconGameSettings(icon_game_settings_png);
	GuiImageData iconLoad(icon_game_load_png);
	GuiImageData iconSave(icon_game_save_png);
	GuiImageData iconDelete(icon_game_delete_png);
	GuiImageData iconReset(icon_game_reset_png);
	GuiImageData iconScreenshot(icon_game_screenshot_png);

	GuiImageData battery(battery_png);
	GuiImageData batteryRed(battery_red_png);
	GuiImageData batteryBar(battery_bar_png);

	GuiTrigger trigHome;
	GuiTrigger trigB;
	GuiTrigger trig1;
	trigHome.SetButtonOnlyTrigger(-1, WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME, PAD_BUTTON_START, WIIDRC_BUTTON_HOME);
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText saveBtnTxt("Save", 22, (GXColor){0, 0, 0, 255});
	GuiImage saveBtnImg(&btnLargeOutline);
	GuiImage saveBtnImgOver(&btnLargeOutlineOver);
	GuiImage saveBtnIcon(&iconSave);
	GuiButton saveBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	saveBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	saveBtn.SetPosition(-200, 120);
	saveBtn.SetLabel(&saveBtnTxt);
	saveBtn.SetImage(&saveBtnImg);
	saveBtn.SetImageOver(&saveBtnImgOver);
	saveBtn.SetIcon(&saveBtnIcon);
	saveBtn.SetSoundOver(&btnSoundOver);
	saveBtn.SetSoundClick(&btnSoundClick);
	saveBtn.SetTrigger(trigA);
	saveBtn.SetTrigger(trig2);
	saveBtn.SetEffectGrow();

	GuiText loadBtnTxt("Load", 22, (GXColor){0, 0, 0, 255});
	GuiImage loadBtnImg(&btnLargeOutline);
	GuiImage loadBtnImgOver(&btnLargeOutlineOver);
	GuiImage loadBtnIcon(&iconLoad);
	GuiButton loadBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	loadBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	loadBtn.SetPosition(0, 120);
	loadBtn.SetLabel(&loadBtnTxt);
	loadBtn.SetImage(&loadBtnImg);
	loadBtn.SetImageOver(&loadBtnImgOver);
	loadBtn.SetIcon(&loadBtnIcon);
	loadBtn.SetSoundOver(&btnSoundOver);
	loadBtn.SetSoundClick(&btnSoundClick);
	loadBtn.SetTrigger(trigA);
	loadBtn.SetTrigger(trig2);
	loadBtn.SetEffectGrow();

	GuiText deleteBtnTxt("Delete", 22, (GXColor){0, 0, 0, 255});
	GuiImage deleteBtnImg(&btnLargeOutline);
	GuiImage deleteBtnImgOver(&btnLargeOutlineOver);
	GuiImage deleteBtnIcon(&iconDelete);
	GuiButton deleteBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	deleteBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	deleteBtn.SetPosition(200, 120);
	deleteBtn.SetLabel(&deleteBtnTxt);
	deleteBtn.SetImage(&deleteBtnImg);
	deleteBtn.SetImageOver(&deleteBtnImgOver);
	deleteBtn.SetIcon(&deleteBtnIcon);
	deleteBtn.SetSoundOver(&btnSoundOver);
	deleteBtn.SetSoundClick(&btnSoundClick);
	deleteBtn.SetTrigger(trigA);
	deleteBtn.SetTrigger(trig2);
	deleteBtn.SetEffectGrow();
	
	GuiText resetBtnTxt("Reset", 22, (GXColor){0, 0, 0, 255});
	GuiImage resetBtnImg(&btnLargeOutline);
	GuiImage resetBtnImgOver(&btnLargeOutlineOver);
	GuiImage resetBtnIcon(&iconReset);
	GuiButton resetBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	resetBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	resetBtn.SetPosition(200, 250);
	resetBtn.SetLabel(&resetBtnTxt);
	resetBtn.SetImage(&resetBtnImg);
	resetBtn.SetImageOver(&resetBtnImgOver);
	resetBtn.SetIcon(&resetBtnIcon);
	resetBtn.SetSoundOver(&btnSoundOver);
	resetBtn.SetSoundClick(&btnSoundClick);
	resetBtn.SetTrigger(trigA);
	resetBtn.SetTrigger(trig2);
	resetBtn.SetEffectGrow();

	GuiText screenshotBtnTxt("Screenshot", 22, (GXColor){0, 0, 0, 255});
	GuiImage screenshotBtnImg(&btnLargeOutline);
	GuiImage screenshotBtnImgOver(&btnLargeOutlineOver);
	GuiImage screenshotBtnIcon(&iconScreenshot);
	GuiButton screenshotBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	screenshotBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	screenshotBtn.SetPosition(0, 250);
	screenshotBtn.SetLabel(&screenshotBtnTxt);
	screenshotBtn.SetImage(&screenshotBtnImg);
	screenshotBtn.SetImageOver(&screenshotBtnImgOver);
	screenshotBtn.SetIcon(&screenshotBtnIcon);
	screenshotBtn.SetSoundOver(&btnSoundOver);
	screenshotBtn.SetSoundClick(&btnSoundClick);
	screenshotBtn.SetTrigger(trigA);
	screenshotBtn.SetTrigger(trig2);
	screenshotBtn.SetEffectGrow();

	GuiText gameSettingsBtnTxt("Game Settings", 22, (GXColor){0, 0, 0, 255});
	gameSettingsBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-20);
	GuiImage gameSettingsBtnImg(&btnLargeOutline);
	GuiImage gameSettingsBtnImgOver(&btnLargeOutlineOver);
	GuiImage gameSettingsBtnIcon(&iconGameSettings);
	GuiButton gameSettingsBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	gameSettingsBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	gameSettingsBtn.SetPosition(-200, 250);
	gameSettingsBtn.SetLabel(&gameSettingsBtnTxt);
	gameSettingsBtn.SetImage(&gameSettingsBtnImg);
	gameSettingsBtn.SetImageOver(&gameSettingsBtnImgOver);
	gameSettingsBtn.SetIcon(&gameSettingsBtnIcon);
	gameSettingsBtn.SetSoundOver(&btnSoundOver);
	gameSettingsBtn.SetSoundClick(&btnSoundClick);
	gameSettingsBtn.SetTrigger(trigA);
	gameSettingsBtn.SetTrigger(trig2);
	gameSettingsBtn.SetEffectGrow();

	GuiText mainmenuBtnTxt("Main Menu", 22, (GXColor){0, 0, 0, 255});
	if(GCSettings.AutoloadGame) {
		mainmenuBtnTxt.SetText("Exit");
	}
	GuiImage mainmenuBtnImg(&btnOutline);
	GuiImage mainmenuBtnImgOver(&btnOutlineOver);
	GuiButton mainmenuBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	mainmenuBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	mainmenuBtn.SetPosition(0, -35);
	mainmenuBtn.SetLabel(&mainmenuBtnTxt);
	mainmenuBtn.SetImage(&mainmenuBtnImg);
	mainmenuBtn.SetImageOver(&mainmenuBtnImgOver);
	mainmenuBtn.SetSoundOver(&btnSoundOver);
	mainmenuBtn.SetSoundClick(&btnSoundClick);
	mainmenuBtn.SetTrigger(trigA);
	mainmenuBtn.SetTrigger(trig2);
	mainmenuBtn.SetEffectGrow();

	GuiText closeBtnTxt("Close", 20, (GXColor){0, 0, 0, 255});
	GuiImage closeBtnImg(&btnCloseOutline);
	GuiImage closeBtnImgOver(&btnCloseOutlineOver);
	GuiButton closeBtn(btnCloseOutline.GetWidth(), btnCloseOutline.GetHeight());
	closeBtn.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	closeBtn.SetPosition(-50, 35);
	closeBtn.SetLabel(&closeBtnTxt);
	closeBtn.SetImage(&closeBtnImg);
	closeBtn.SetImageOver(&closeBtnImgOver);
	closeBtn.SetSoundOver(&btnSoundOver);
	closeBtn.SetSoundClick(&btnSoundClick);
	closeBtn.SetTrigger(trigA);
	closeBtn.SetTrigger(trig2);
	closeBtn.SetTrigger(&trigHome);
	closeBtn.SetTrigger(&trigB);
	closeBtn.SetTrigger(&trig1);
	closeBtn.SetEffectGrow();

	#ifdef HW_RVL
	int i;
	char txt[3];
	bool status[4] = { false, false, false, false };
	int level[4] = { 0, 0, 0, 0 };
	bool newStatus;
	int newLevel;
	GuiText * batteryTxt[4];
	GuiImage * batteryImg[4];
	GuiImage * batteryBarImg[4];

	for(i=0; i < 4; i++)
	{
		sprintf(txt, "P%d", i+1);

		batteryTxt[i] = new GuiText(txt, 20, (GXColor){43, 47, 54, 255});
		batteryTxt[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		batteryImg[i] = new GuiImage(&battery);
		batteryImg[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		batteryImg[i]->SetPosition(30, 0);
		batteryBarImg[i] = new GuiImage(&batteryBar);
		batteryBarImg[i]->SetTile(0);
		batteryBarImg[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		batteryBarImg[i]->SetPosition(34, 0);

		batteryBtn[i] = new GuiButton(70, 20);
		batteryBtn[i]->SetLabel(batteryTxt[i]);
		batteryBtn[i]->SetImage(batteryImg[i]);
		batteryBtn[i]->SetIcon(batteryBarImg[i]);
		batteryBtn[i]->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
		batteryBtn[i]->SetTrigger(trigA);
		batteryBtn[i]->SetSoundOver(&btnSoundOver);
		batteryBtn[i]->SetSoundClick(&btnSoundClick);
		batteryBtn[i]->SetSelectable(false);
		batteryBtn[i]->SetState(STATE_DISABLED);
		batteryBtn[i]->SetAlpha(150);
	}

	batteryBtn[0]->SetPosition(45, -65);
	batteryBtn[1]->SetPosition(135, -65);
	batteryBtn[2]->SetPosition(45, -40);
	batteryBtn[3]->SetPosition(135, -40);
	#endif

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&titleTxt);
	w.Append(&saveBtn);
	w.Append(&loadBtn);
	w.Append(&deleteBtn);
	w.Append(&resetBtn);
	w.Append(&screenshotBtn);
	w.Append(&gameSettingsBtn);

	if(GCSettings.DisplayVM == 1) // show memory usage
	{
		w.Append(&memTxt);
	}

	#ifdef HW_RVL
	w.Append(batteryBtn[0]);
	w.Append(batteryBtn[1]);
	w.Append(batteryBtn[2]);
	w.Append(batteryBtn[3]);
	#endif

	w.Append(&mainmenuBtn);
	w.Append(&closeBtn);

	btnLogo->SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	btnLogo->SetPosition(-50, -40);
	mainWindow->Append(&w);

	if(lastMenu == MENU_NONE)
	{
		enterSound->Play();
		bgTopImg->SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_IN, 35);
		closeBtn.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_IN, 35);
		titleTxt.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_IN, 35);
		memTxt.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_IN, 35);
		mainmenuBtn.SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_IN, 35);
		bgBottomImg->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_IN, 35);
		btnLogo->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_IN, 35);
		#ifdef HW_RVL
		batteryBtn[0]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_IN, 35);
		batteryBtn[1]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_IN, 35);
		batteryBtn[2]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_IN, 35);
		batteryBtn[3]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_IN, 35);
		#endif

		w.SetEffect(EFFECT_FADE, 15);
	}

	ResumeGui();
	
	if(lastMenu == MENU_NONE)
		AutoSave();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		#ifdef HW_RVL
		for(i=0; i < 4; i++)
		{
			if(WPAD_Probe(i, NULL) == WPAD_ERR_NONE)
			{
				newStatus = true;
				newLevel = (userInput[i].wpad->battery_level / 100.0) * 4;
				if(newLevel > 4) newLevel = 4;
			}
			else
			{
				newStatus = false;
				newLevel = 0;
			}
			
			if(status[i] != newStatus || level[i] != newLevel)
			{
				if(newStatus == true) // controller connected
				{
					batteryBtn[i]->SetAlpha(255);
					batteryBtn[i]->SetState(STATE_DEFAULT);
					batteryBarImg[i]->SetTile(newLevel);

					if(newLevel == 0)
						batteryImg[i]->SetImage(&batteryRed);
					else
						batteryImg[i]->SetImage(&battery);
				}
				else // controller not connected
				{
					batteryBtn[i]->SetAlpha(150);
					batteryBtn[i]->SetState(STATE_DISABLED);
					batteryBarImg[i]->SetTile(0);
					batteryImg[i]->SetImage(&battery);
				}
				status[i] = newStatus;
				level[i] = newLevel;
			}
		}
		#endif

		if(saveBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAME_SAVE;
		}
		else if(loadBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAME_LOAD;
		}
		else if(deleteBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAME_DELETE;
		}
		else if(resetBtn.GetState() == STATE_CLICKED)
		{
			if (WindowPrompt("Reset Game", "Are you sure that you want to reset this game? Any unsaved progress will be lost.", "OK", "Cancel"))
			{
				S9xSoftReset ();
				menu = MENU_EXIT;
			}
		}
		else if(screenshotBtn.GetState() == STATE_CLICKED)
		{
			if (WindowPrompt("Preview Screenshot", "Save a new Preview Screenshot? Current Screenshot image will be overwritten.", "OK", "Cancel"))
			{
				snprintf(filepath, 1024, "%s%s/%s", pathPrefix[GCSettings.SaveMethod], GCSettings.ScreenshotsFolder, Memory.ROMFilename);
				SavePreviewImg(filepath, NOTSILENT); 
			}
		}
		else if(gameSettingsBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS;
		}
#ifdef HW_RVL
		else if(batteryBtn[0]->GetState() == STATE_CLICKED)
		{
			PlayerMappingWindow(0);
		}
		else if(batteryBtn[1]->GetState() == STATE_CLICKED)
		{
			PlayerMappingWindow(1);
		}
		else if(batteryBtn[2]->GetState() == STATE_CLICKED)
		{
			PlayerMappingWindow(2);
		}
		else if(batteryBtn[3]->GetState() == STATE_CLICKED)
		{
			PlayerMappingWindow(3);
		}
#endif
		else if(mainmenuBtn.GetState() == STATE_CLICKED)
		{
			if (WindowPrompt("Quit Game", "Quit this game? Any unsaved progress will be lost.", "OK", "Cancel"))
			{
				HaltGui();
				mainWindow->Remove(gameScreenImg);
				delete gameScreenImg;
				delete gameScreen;
				gameScreen = NULL;
				ClearScreenshot();
				if(GCSettings.AutoloadGame) {
					ExitApp();
				}
				else {
					gameScreenImg = new GuiImage(screenwidth, screenheight, (GXColor){238, 241, 245, 255});
					gameScreenImg->ColorStripe(0);
					mainWindow->Insert(gameScreenImg, 0);
					ResumeGui();
					#ifndef NO_SOUND
					bgMusic->Play(); // startup music
					#endif
					menu = MENU_GAMESELECTION;
				}
			}
		}
		else if(closeBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_EXIT;

			exitSound->Play();
			bgTopImg->SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			closeBtn.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			titleTxt.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			memTxt.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			mainmenuBtn.SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			bgBottomImg->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			btnLogo->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			#ifdef HW_RVL
			batteryBtn[0]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			batteryBtn[1]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			batteryBtn[2]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			batteryBtn[3]->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			#endif

			w.SetEffect(EFFECT_FADE, -15);
			usleep(350000); // wait for effects to finish
		}
	}

	HaltGui();

	#ifdef HW_RVL
	for(i=0; i < 4; i++)
	{
		delete batteryTxt[i];
		delete batteryImg[i];
		delete batteryBarImg[i];
		delete batteryBtn[i];
	}
	#endif

	mainWindow->Remove(&w);
	return menu;
}

/****************************************************************************
 * FindGameSaveNum
 *
 * Determines the save file number of the given file name
 * Returns -1 if none is found
 ***************************************************************************/
static int FindGameSaveNum(char * savefile, int device)
{
	int n = -1;
	int romlen = strlen(Memory.ROMFilename);
	int savelen = strlen(savefile);

	int diff = savelen-romlen;

	if(strncmp(savefile, Memory.ROMFilename, romlen) != 0)
		return -1;

	if(savefile[romlen] == ' ')
	{
		if(diff == 5 && strncmp(&savefile[romlen+1], "Auto", 4) == 0)
			n = 0; // found Auto save
		else if(diff == 2 || diff == 3)
			n = atoi(&savefile[romlen+1]);
	}

	if(n >= 0 && n < MAX_SAVES)
		return n;
	else
		return -1;
}

/****************************************************************************
 * MenuGameSaves
 *
 * Allows the user to load or save progress.
 ***************************************************************************/
static int MenuGameSaves(int action)
{
	int menu = MENU_NONE;
	int ret;
	int i, n, type, len, len2;
	int j = 0;
	SaveList saves;
	char filepath[1024];
	char deletepath[1024];
	char scrfile[1024];
	char tmp[MAXJOLIET+1];
	struct stat filestat;
	struct tm * timeinfo;
	int device = GCSettings.SaveMethod;

	if(device == DEVICE_AUTO)
		autoSaveMethod(NOTSILENT);

	if(!ChangeInterface(device, NOTSILENT))
		return MENU_GAME;

	GuiText titleTxt(NULL, 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	if(action == 0)
		titleTxt.SetText("Load Game");
	else if (action == 2)
		titleTxt.SetText("Delete Saves");
	else
		titleTxt.SetText("Save Game");

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData btnCloseOutline(button_small_png);
	GuiImageData btnCloseOutlineOver(button_small_over_png);

	GuiTrigger trigHome;
	GuiTrigger trigB;
	GuiTrigger trig1;
	trigHome.SetButtonOnlyTrigger(-1, WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME, PAD_BUTTON_START, WIIDRC_BUTTON_HOME);
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiText closeBtnTxt("Close", 20, (GXColor){0, 0, 0, 255});
	GuiImage closeBtnImg(&btnCloseOutline);
	GuiImage closeBtnImgOver(&btnCloseOutlineOver);
	GuiButton closeBtn(btnCloseOutline.GetWidth(), btnCloseOutline.GetHeight());
	closeBtn.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	closeBtn.SetPosition(-50, 35);
	closeBtn.SetLabel(&closeBtnTxt);
	closeBtn.SetImage(&closeBtnImg);
	closeBtn.SetImageOver(&closeBtnImgOver);
	closeBtn.SetSoundOver(&btnSoundOver);
	closeBtn.SetSoundClick(&btnSoundClick);
	closeBtn.SetTrigger(trigA);
	closeBtn.SetTrigger(trig2);
	closeBtn.SetTrigger(&trigHome);
	closeBtn.SetEffectGrow();

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	w.Append(&closeBtn);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	memset(&saves, 0, sizeof(saves));

	sprintf(browser.dir, "%s%s", pathPrefix[GCSettings.SaveMethod], GCSettings.SaveFolder);
	ParseDirectory(true, false);

	len = strlen(Memory.ROMFilename);

	// find matching files
	AllocSaveBuffer();

	for(i=0; i < browser.numEntries; i++)
	{
		len2 = strlen(browserList[i].filename);

		if(len2 < 6 || len2-len < 5)
			continue;

		if(strncmp(&browserList[i].filename[len2-4], ".srm", 4) == 0)
			type = FILE_SRAM;
		else if(strncmp(&browserList[i].filename[len2-4], ".frz", 4) == 0)
			type = FILE_SNAPSHOT;
		else
			continue;

		strcpy(tmp, browserList[i].filename);
		tmp[len2-4] = 0;
		n = FindGameSaveNum(tmp, device);

		if(n >= 0)
		{
			saves.type[j] = type;
			saves.files[saves.type[j]][n] = 1;
			strcpy(saves.filename[j], browserList[i].filename);

			if(saves.type[j] == FILE_SNAPSHOT)
			{
				sprintf(scrfile, "%s%s/%s.png", pathPrefix[GCSettings.SaveMethod], GCSettings.SaveFolder, tmp);

				memset(savebuffer, 0, SAVEBUFFERSIZE);
				if(LoadFile(scrfile, SILENT))
					saves.previewImg[j] = new GuiImageData(savebuffer, 64, 48);
			}
			snprintf(filepath, 1024, "%s%s/%s", pathPrefix[GCSettings.SaveMethod], GCSettings.SaveFolder, saves.filename[j]);
			if (stat(filepath, &filestat) == 0)
			{
				timeinfo = localtime(&filestat.st_mtime);
				strftime(saves.date[j], 20, "%a %b %d", timeinfo);
				strftime(saves.time[j], 10, "%I:%M %p", timeinfo);
			}
			j++;
		}
	}

	FreeSaveBuffer();
	saves.length = j;

	if((saves.length == 0 && action == 0) || (saves.length == 0 && action == 2)) 
	{
		InfoPrompt("No game saves found.");
		menu = MENU_GAME;
	}

	GuiSaveBrowser saveBrowser(552, 248, &saves, action);
	saveBrowser.SetPosition(0, 108);
	saveBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);

	HaltGui();
	mainWindow->Append(&saveBrowser);
	mainWindow->ChangeFocus(&saveBrowser);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = saveBrowser.GetClickedSave();

		//load, save and delete save games
		if(ret > -3)
		{
			int result = 0;

			if(action == 0) // load
			{
				MakeFilePath(filepath, saves.type[ret], saves.filename[ret]);
				switch(saves.type[ret])
				{
					case FILE_SRAM:
						result = LoadSRAM(filepath, NOTSILENT);
						break;
					case FILE_SNAPSHOT:
						result = LoadSnapshot (filepath, NOTSILENT);
						break;
				}
				if(result)
					menu = MENU_EXIT;
			}
			else if(action == 2) // delete RAM/State
			{
				if (WindowPrompt("Delete File", "Delete this save file? Deleted files can not be restored.", "OK", "Cancel"))
				{
					MakeFilePath(filepath, saves.type[ret], saves.filename[ret]);
					switch(saves.type[ret])
					{
						case FILE_SRAM:
							strncpy(deletepath, filepath, 1024);
							deletepath[strlen(deletepath)-4] = 0;
							sprintf(deletepath, "%s.srm", deletepath);
							remove(deletepath); // Delete the *.srm file (Battery save file)
						break;
						case FILE_SNAPSHOT:
							strncpy(deletepath, filepath, 1024);
							deletepath[strlen(deletepath)-4] = 0;
							sprintf(deletepath, "%s.png", deletepath);
							remove(deletepath); // Delete the *.png file (Screenshot file)
							strncpy(deletepath, filepath, 1024);
							deletepath[strlen(deletepath)-4] = 0;
							sprintf(deletepath, "%s.frz", deletepath);
							remove(deletepath); // Delete the *.frz file (Save State file)
						break;
					}							
				}
				menu = MENU_GAME_DELETE;
			}
			else // save
			{
				if(ret == -2) // new Snapshot
				{
					for(i=1; i < 100; i++)
						if(saves.files[FILE_SNAPSHOT][i] == 0)
							break;

					if(i < 100)
					{
						MakeFilePath(filepath, FILE_SNAPSHOT, Memory.ROMFilename, i);
						SaveSnapshot(filepath, NOTSILENT);
						menu = MENU_GAME_SAVE;
					}
				}
				else if(ret == -1 && GCSettings.HideSRAMSaving == 0) // Hide New SRAM button
				{
					for(i=1; i < 100; i++)
						if(saves.files[FILE_SRAM][i] == 0)
							break;

					if(i < 100)
					{
						MakeFilePath(filepath, FILE_SRAM, Memory.ROMFilename, i);
						SaveSRAM(filepath, NOTSILENT);
						menu = MENU_GAME_SAVE;
					}
				}
				else // Overwrite SRAM/Snapshot
				{
					MakeFilePath(filepath, saves.type[ret], saves.filename[ret]);
					switch(saves.type[ret])
					{
						case FILE_SRAM:
							SaveSRAM(filepath, NOTSILENT);
							break;
						case FILE_SNAPSHOT:
							SaveSnapshot(filepath, NOTSILENT);
							break;
					}
					menu = MENU_GAME_SAVE;
				}
			}
		}
		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAME;
		}
		else if(closeBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_EXIT;

			exitSound->Play();
			bgTopImg->SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			closeBtn.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			titleTxt.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			backBtn.SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			bgBottomImg->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			btnLogo->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);

			w.SetEffect(EFFECT_FADE, -15);

			usleep(350000); // wait for effects to finish
		}
	}

	HaltGui();

	for(i=0; i < saves.length; i++)
		if(saves.previewImg[i])
			delete saves.previewImg[i];

	mainWindow->Remove(&saveBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	ResetBrowser();
	return menu;
}

/****************************************************************************
 * MenuGameSettings
 ***************************************************************************/
static int MenuGameSettings()
{
	int menu = MENU_NONE;

	GuiText titleTxt("Game Settings", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData btnLargeOutline(button_large_png);
	GuiImageData btnLargeOutlineOver(button_large_over_png);
	GuiImageData iconMappings(icon_settings_mappings_png);
	GuiImageData iconVideo(icon_settings_video_png);
	GuiImageData iconAudio(icon_settings_audio_png);
	GuiImageData iconController(icon_game_controllers_png);
	GuiImageData iconCheats(icon_game_cheats_png);
	GuiImageData iconHacks(icon_settings_hacks_png);
	GuiImageData btnCloseOutline(button_small_png);
	GuiImageData btnCloseOutlineOver(button_small_over_png);

	GuiTrigger trigHome;
	GuiTrigger trigB;
	GuiTrigger trig1;
	trigHome.SetButtonOnlyTrigger(-1, WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME, PAD_BUTTON_START, WIIDRC_BUTTON_HOME);
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText mappingBtnTxt("Button Mappings", 22, (GXColor){0, 0, 0, 255});
	mappingBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-30);
	GuiImage mappingBtnImg(&btnLargeOutline);
	GuiImage mappingBtnImgOver(&btnLargeOutlineOver);
	GuiImage mappingBtnIcon(&iconMappings);
	GuiButton mappingBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	mappingBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	mappingBtn.SetPosition(-200, 120);
	mappingBtn.SetLabel(&mappingBtnTxt);
	mappingBtn.SetImage(&mappingBtnImg);
	mappingBtn.SetImageOver(&mappingBtnImgOver);
	mappingBtn.SetIcon(&mappingBtnIcon);
	mappingBtn.SetSoundOver(&btnSoundOver);
	mappingBtn.SetSoundClick(&btnSoundClick);
	mappingBtn.SetTrigger(trigA);
	mappingBtn.SetTrigger(trig2);
	mappingBtn.SetEffectGrow();

	GuiText audioBtnTxt("Audio", 22, (GXColor){0, 0, 0, 255});
	audioBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-20);
	GuiImage audioBtnImg(&btnLargeOutline);
	GuiImage audioBtnImgOver(&btnLargeOutlineOver);
	GuiImage audioBtnIcon(&iconAudio);
	GuiButton audioBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	audioBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	audioBtn.SetPosition(0, 120);
	audioBtn.SetLabel(&audioBtnTxt);
	audioBtn.SetImage(&audioBtnImg);
	audioBtn.SetImageOver(&audioBtnImgOver);
	audioBtn.SetIcon(&audioBtnIcon);
	audioBtn.SetSoundOver(&btnSoundOver);
	audioBtn.SetSoundClick(&btnSoundClick);
	audioBtn.SetTrigger(trigA);
	audioBtn.SetTrigger(trig2);
	audioBtn.SetEffectGrow();

	GuiText videoBtnTxt("Video", 22, (GXColor){0, 0, 0, 255});
	videoBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-20);
	GuiImage videoBtnImg(&btnLargeOutline);
	GuiImage videoBtnImgOver(&btnLargeOutlineOver);
	GuiImage videoBtnIcon(&iconVideo);
	GuiButton videoBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	videoBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	videoBtn.SetPosition(200, 120);
	videoBtn.SetLabel(&videoBtnTxt);
	videoBtn.SetImage(&videoBtnImg);
	videoBtn.SetImageOver(&videoBtnImgOver);
	videoBtn.SetIcon(&videoBtnIcon);
	videoBtn.SetSoundOver(&btnSoundOver);
	videoBtn.SetSoundClick(&btnSoundClick);
	videoBtn.SetTrigger(trigA);
	videoBtn.SetTrigger(trig2);
	videoBtn.SetEffectGrow();

	GuiText controllerBtnTxt("Controller", 22, (GXColor){0, 0, 0, 255});
	GuiImage controllerBtnImg(&btnLargeOutline);
	GuiImage controllerBtnImgOver(&btnLargeOutlineOver);
	GuiImage controllerBtnIcon(&iconController);
	GuiButton controllerBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	controllerBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	controllerBtn.SetPosition(-200, 250);
	controllerBtn.SetLabel(&controllerBtnTxt);
	controllerBtn.SetImage(&controllerBtnImg);
	controllerBtn.SetImageOver(&controllerBtnImgOver);
	controllerBtn.SetIcon(&controllerBtnIcon);
	controllerBtn.SetSoundOver(&btnSoundOver);
	controllerBtn.SetSoundClick(&btnSoundClick);
	controllerBtn.SetTrigger(trigA);
	controllerBtn.SetTrigger(trig2);
	controllerBtn.SetEffectGrow();

	GuiText cheatsBtnTxt("Cheats", 22, (GXColor){0, 0, 0, 255});
	GuiImage cheatsBtnImg(&btnLargeOutline);
	GuiImage cheatsBtnImgOver(&btnLargeOutlineOver);
	GuiImage cheatsBtnIcon(&iconCheats);
	GuiButton cheatsBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	cheatsBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	cheatsBtn.SetPosition(0, 250);
	cheatsBtn.SetLabel(&cheatsBtnTxt);
	cheatsBtn.SetImage(&cheatsBtnImg);
	cheatsBtn.SetImageOver(&cheatsBtnImgOver);
	cheatsBtn.SetIcon(&cheatsBtnIcon);
	cheatsBtn.SetSoundOver(&btnSoundOver);
	cheatsBtn.SetSoundClick(&btnSoundClick);
	cheatsBtn.SetTrigger(trigA);
	cheatsBtn.SetTrigger(trig2);
	cheatsBtn.SetEffectGrow();

	GuiText hacksBtnTxt("Emulator Hacks", 22, (GXColor){0, 0, 0, 255});
	hacksBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-20);
	GuiImage hacksBtnImg(&btnLargeOutline);
	GuiImage hacksBtnImgOver(&btnLargeOutlineOver);
	GuiImage hacksBtnIcon(&iconHacks);
	GuiButton hacksBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	hacksBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	hacksBtn.SetPosition(200, 250);
	hacksBtn.SetLabel(&hacksBtnTxt);
	hacksBtn.SetImage(&hacksBtnImg);
	hacksBtn.SetImageOver(&hacksBtnImgOver);
	hacksBtn.SetIcon(&hacksBtnIcon);
	hacksBtn.SetSoundOver(&btnSoundOver);
	hacksBtn.SetSoundClick(&btnSoundClick);
	hacksBtn.SetTrigger(trigA);
	hacksBtn.SetTrigger(trig2);
	hacksBtn.SetEffectGrow();

	GuiText closeBtnTxt("Close", 20, (GXColor){0, 0, 0, 255});
	GuiImage closeBtnImg(&btnCloseOutline);
	GuiImage closeBtnImgOver(&btnCloseOutlineOver);
	GuiButton closeBtn(btnCloseOutline.GetWidth(), btnCloseOutline.GetHeight());
	closeBtn.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	closeBtn.SetPosition(-50, 35);
	closeBtn.SetLabel(&closeBtnTxt);
	closeBtn.SetImage(&closeBtnImg);
	closeBtn.SetImageOver(&closeBtnImgOver);
	closeBtn.SetSoundOver(&btnSoundOver);
	closeBtn.SetSoundClick(&btnSoundClick);
	closeBtn.SetTrigger(trigA);
	closeBtn.SetTrigger(trig2);
	closeBtn.SetTrigger(&trigHome);
	closeBtn.SetEffectGrow();

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&titleTxt);
	w.Append(&mappingBtn);
	w.Append(&videoBtn);
	w.Append(&audioBtn);
	w.Append(&controllerBtn);
	w.Append(&hacksBtn);
	w.Append(&cheatsBtn);
	w.Append(&closeBtn);
	w.Append(&backBtn);
	
	mainWindow->Append(&w);

	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		if(mappingBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS;
		}
		else if(videoBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_VIDEO;
		}
		else if(audioBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_AUDIO;
		}
		else if(controllerBtn.GetState() == STATE_CLICKED)
		{
			ControllerWindow();
		}
		else if(cheatsBtn.GetState() == STATE_CLICKED)
		{
			cheatsBtn.ResetState();
			if(Cheat.g.size() > 0)
				menu = MENU_GAMESETTINGS_CHEATS;
			else
				InfoPrompt("Cheats file not found!");
		}
		else if(hacksBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_HACKS;
		}
		else if(closeBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_EXIT;

			exitSound->Play();
			bgTopImg->SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			closeBtn.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			titleTxt.SetEffect(EFFECT_SLIDE_TOP | EFFECT_SLIDE_OUT, 15);
			backBtn.SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			bgBottomImg->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);
			btnLogo->SetEffect(EFFECT_SLIDE_BOTTOM | EFFECT_SLIDE_OUT, 15);

			w.SetEffect(EFFECT_FADE, -15);

			usleep(350000); // wait for effects to finish
		}
		else if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAME;
		}
	}

	HaltGui();
	mainWindow->Remove(&w);
	return menu;
}

/****************************************************************************
 * MenuGameCheats
 *
 * Displays a list of cheats available, and allows the user to enable/disable
 * them.
 ***************************************************************************/
static int MenuGameCheats()
{
	int menu = MENU_NONE;
	int ret;
	u16 i = 0;
	OptionList options;

	for(i=0; i < Cheat.g.size(); i++)
	{
		snprintf (options.name[i], 50, "%s", Cheat.g[i].name);
		sprintf (options.value[i], "%s", Cheat.g[i].enabled == true ? "On" : "Off");
	}

	options.length = i;

	GuiText titleTxt("Game Settings - Cheats", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	optionBrowser.SetCol2Position(380);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		if(ret >= 0)
		{
			ToggleCheat(ret);
			sprintf (options.value[ret], "%s", Cheat.g[ret].enabled == true ? "On" : "Off");
			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	return menu;
}

/****************************************************************************
 * MenuSettingsMappings
 ***************************************************************************/
static int MenuSettingsMappings()
{
	int menu = MENU_NONE;

	GuiText titleTxt("Game Settings - Button Mappings", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData btnLargeOutline(button_large_png);
	GuiImageData btnLargeOutlineOver(button_large_over_png);
	GuiImageData iconSNESController(icon_settings_snescontroller_png);
	GuiImageData iconMouse(icon_settings_mouse_png);
	GuiImageData iconSuperscope(icon_settings_superscope_png);
	GuiImageData iconJustifier(icon_settings_justifier_png);
	GuiImageData iconOther(icon_settings_other_png);

	GuiText snesBtnTxt("SNES Controller", 22, (GXColor){0, 0, 0, 255});
	snesBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-40);
	GuiImage snesBtnImg(&btnLargeOutline);
	GuiImage snesBtnImgOver(&btnLargeOutlineOver);
	GuiImage snesBtnIcon(&iconSNESController);
	GuiButton snesBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	snesBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	snesBtn.SetPosition(-125, 120);
	snesBtn.SetLabel(&snesBtnTxt);
	snesBtn.SetImage(&snesBtnImg);
	snesBtn.SetImageOver(&snesBtnImgOver);
	snesBtn.SetIcon(&snesBtnIcon);
	snesBtn.SetSoundOver(&btnSoundOver);
	snesBtn.SetSoundClick(&btnSoundClick);
	snesBtn.SetTrigger(trigA);
	snesBtn.SetTrigger(trig2);
	snesBtn.SetEffectGrow();

	GuiText mouseBtnTxt("SNES Mouse", 22, (GXColor){0, 0, 0, 255});
	mouseBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-55);
	GuiImage mouseBtnImg(&btnLargeOutline);
	GuiImage mouseBtnImgOver(&btnLargeOutlineOver);
	GuiImage mouseBtnIcon(&iconMouse);
	GuiButton mouseBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	mouseBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	mouseBtn.SetPosition(125, 120);
	mouseBtn.SetLabel(&mouseBtnTxt);
	mouseBtn.SetImage(&mouseBtnImg);
	mouseBtn.SetImageOver(&mouseBtnImgOver);
	mouseBtn.SetIcon(&mouseBtnIcon);
	mouseBtn.SetSoundOver(&btnSoundOver);
	mouseBtn.SetSoundClick(&btnSoundClick);
	mouseBtn.SetTrigger(trigA);
	mouseBtn.SetTrigger(trig2);
	mouseBtn.SetEffectGrow();

	GuiText superscopeBtnTxt("Super Scope", 22, (GXColor){0, 0, 0, 255});
	superscopeBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-20);
	GuiImage superscopeBtnImg(&btnLargeOutline);
	GuiImage superscopeBtnImgOver(&btnLargeOutlineOver);
	GuiImage superscopeBtnIcon(&iconSuperscope);
	GuiButton superscopeBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	superscopeBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	superscopeBtn.SetPosition(-200, 250);
	superscopeBtn.SetLabel(&superscopeBtnTxt);
	superscopeBtn.SetImage(&superscopeBtnImg);
	superscopeBtn.SetImageOver(&superscopeBtnImgOver);
	superscopeBtn.SetIcon(&superscopeBtnIcon);
	superscopeBtn.SetSoundOver(&btnSoundOver);
	superscopeBtn.SetSoundClick(&btnSoundClick);
	superscopeBtn.SetTrigger(trigA);
	superscopeBtn.SetTrigger(trig2);
	superscopeBtn.SetEffectGrow();

	GuiText justifierBtnTxt("Justifier", 22, (GXColor){0, 0, 0, 255});
	GuiImage justifierBtnImg(&btnLargeOutline);
	GuiImage justifierBtnImgOver(&btnLargeOutlineOver);
	GuiImage justifierBtnIcon(&iconJustifier);
	GuiButton justifierBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	justifierBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	justifierBtn.SetPosition(0, 250);
	justifierBtn.SetLabel(&justifierBtnTxt);
	justifierBtn.SetImage(&justifierBtnImg);
	justifierBtn.SetImageOver(&justifierBtnImgOver);
	justifierBtn.SetIcon(&justifierBtnIcon);
	justifierBtn.SetSoundOver(&btnSoundOver);
	justifierBtn.SetSoundClick(&btnSoundClick);
	justifierBtn.SetTrigger(trigA);
	justifierBtn.SetTrigger(trig2);
	justifierBtn.SetEffectGrow();

	GuiText otherBtnTxt("Other Mappings", 22, (GXColor){0, 0, 0, 255});
	otherBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-20);
	GuiImage otherBtnImg(&btnLargeOutline);
	GuiImage otherBtnImgOver(&btnLargeOutlineOver);
	GuiImage otherBtnIcon(&iconOther);
	GuiButton otherBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	otherBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	otherBtn.SetPosition(200, 250);
	otherBtn.SetLabel(&otherBtnTxt);
	otherBtn.SetImage(&otherBtnImg);
	otherBtn.SetImageOver(&otherBtnImgOver);
	otherBtn.SetIcon(&otherBtnIcon);
	otherBtn.SetSoundOver(&btnSoundOver);
	otherBtn.SetSoundClick(&btnSoundClick);
	otherBtn.SetTrigger(trigA);
	otherBtn.SetTrigger(trig2);
	otherBtn.SetEffectGrow();

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&titleTxt);
	w.Append(&snesBtn);
	w.Append(&mouseBtn);
	w.Append(&superscopeBtn);
	w.Append(&justifierBtn);
	w.Append(&otherBtn);

	w.Append(&backBtn);

	mainWindow->Append(&w);

	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		if(snesBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_CTRL;
			mapMenuCtrlSNES = CTRL_PAD;
		}
		else if(superscopeBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_CTRL;
			mapMenuCtrlSNES = CTRL_SCOPE;
		}
		else if(mouseBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_CTRL;
			mapMenuCtrlSNES = CTRL_MOUSE;
		}
		else if(justifierBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_CTRL;
			mapMenuCtrlSNES = CTRL_JUST;
		}
		else if(otherBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_OTHER;
		}
		else if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&w);
	return menu;
}

static int MenuSettingsMappingsController()
{
	int menu = MENU_NONE;
	char menuTitle[100];
	char menuSubtitle[100];

	sprintf(menuTitle, "Game Settings - Button Mappings");
	GuiText titleTxt(menuTitle, 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,30);

	sprintf(menuSubtitle, "%s", ctrlName[mapMenuCtrlSNES]);
	GuiText subtitleTxt(menuSubtitle, 20, (GXColor){43, 47, 54, 255});
	subtitleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	subtitleTxt.SetPosition(50,60);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData btnLargeOutline(button_large_png);
	GuiImageData btnLargeOutlineOver(button_large_over_png);
	GuiImageData iconWiimote(icon_settings_wiimote_png);
	GuiImageData iconClassic(icon_settings_classic_png);
	GuiImageData iconGamecube(icon_settings_gamecube_png);
	GuiImageData iconNunchuk(icon_settings_nunchuk_png);
	GuiImageData iconWiiupro(icon_settings_wiiupro_png);
	GuiImageData iconDrc(icon_settings_drc_png);

	GuiText gamecubeBtnTxt("GameCube Controller", 22, (GXColor){0, 0, 0, 255});
	gamecubeBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-30);
	GuiImage gamecubeBtnImg(&btnLargeOutline);
	GuiImage gamecubeBtnImgOver(&btnLargeOutlineOver);
	GuiImage gamecubeBtnIcon(&iconGamecube);
	GuiButton gamecubeBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	gamecubeBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	gamecubeBtn.SetPosition(-125, 120);
	gamecubeBtn.SetLabel(&gamecubeBtnTxt);
	gamecubeBtn.SetImage(&gamecubeBtnImg);
	gamecubeBtn.SetImageOver(&gamecubeBtnImgOver);
	gamecubeBtn.SetIcon(&gamecubeBtnIcon);
	gamecubeBtn.SetSoundOver(&btnSoundOver);
	gamecubeBtn.SetSoundClick(&btnSoundClick);
	gamecubeBtn.SetTrigger(trigA);
	gamecubeBtn.SetTrigger(trig2);
	gamecubeBtn.SetEffectGrow();

	GuiText wiimoteBtnTxt("Wiimote", 22, (GXColor){0, 0, 0, 255});
	GuiImage wiimoteBtnImg(&btnLargeOutline);
	GuiImage wiimoteBtnImgOver(&btnLargeOutlineOver);
	GuiImage wiimoteBtnIcon(&iconWiimote);
	GuiButton wiimoteBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	wiimoteBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	wiimoteBtn.SetPosition(125, 120);
	wiimoteBtn.SetLabel(&wiimoteBtnTxt);
	wiimoteBtn.SetImage(&wiimoteBtnImg);
	wiimoteBtn.SetImageOver(&wiimoteBtnImgOver);
	wiimoteBtn.SetIcon(&wiimoteBtnIcon);
	wiimoteBtn.SetSoundOver(&btnSoundOver);
	wiimoteBtn.SetSoundClick(&btnSoundClick);
	wiimoteBtn.SetTrigger(trigA);
	wiimoteBtn.SetTrigger(trig2);
	wiimoteBtn.SetEffectGrow();

	GuiText drcBtnTxt("Wii U GamePad", 22, (GXColor){0, 0, 0, 255});
	drcBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-30);
	GuiImage drcBtnImg(&btnLargeOutline);
	GuiImage drcBtnImgOver(&btnLargeOutlineOver);
	GuiImage drcBtnIcon(&iconDrc);
	GuiButton drcBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	drcBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	drcBtn.SetPosition(200, 120);
	drcBtn.SetLabel(&drcBtnTxt);
	drcBtn.SetImage(&drcBtnImg);
	drcBtn.SetImageOver(&drcBtnImgOver);
	drcBtn.SetIcon(&drcBtnIcon);
	drcBtn.SetSoundOver(&btnSoundOver);
	drcBtn.SetSoundClick(&btnSoundClick);
	drcBtn.SetTrigger(trigA);
	drcBtn.SetTrigger(trig2);
	drcBtn.SetEffectGrow();

	GuiText classicBtnTxt("Classic Controller", 22, (GXColor){0, 0, 0, 255});
	classicBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-30);
	GuiImage classicBtnImg(&btnLargeOutline);
	GuiImage classicBtnImgOver(&btnLargeOutlineOver);
	GuiImage classicBtnIcon(&iconClassic);
	GuiButton classicBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	classicBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	classicBtn.SetPosition(-200, 250);
	classicBtn.SetLabel(&classicBtnTxt);
	classicBtn.SetImage(&classicBtnImg);
	classicBtn.SetImageOver(&classicBtnImgOver);
	classicBtn.SetIcon(&classicBtnIcon);
	classicBtn.SetSoundOver(&btnSoundOver);
	classicBtn.SetSoundClick(&btnSoundClick);
	classicBtn.SetTrigger(trigA);
	classicBtn.SetTrigger(trig2);
	classicBtn.SetEffectGrow();

	GuiText nunchukBtnTxt1("Wiimote", 22, (GXColor){0, 0, 0, 255});
	GuiText nunchukBtnTxt2("&", 18, (GXColor){0, 0, 0, 255});
	GuiText nunchukBtnTxt3("Nunchuk", 22, (GXColor){0, 0, 0, 255});
	nunchukBtnTxt1.SetPosition(0, -20);
	nunchukBtnTxt3.SetPosition(0, +20);
	GuiImage nunchukBtnImg(&btnLargeOutline);
	GuiImage nunchukBtnImgOver(&btnLargeOutlineOver);
	GuiImage nunchukBtnIcon(&iconNunchuk);
	GuiButton nunchukBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	nunchukBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	nunchukBtn.SetPosition(0, 250);
	nunchukBtn.SetLabel(&nunchukBtnTxt1, 0);
	nunchukBtn.SetLabel(&nunchukBtnTxt2, 1);
	nunchukBtn.SetLabel(&nunchukBtnTxt3, 2);
	nunchukBtn.SetImage(&nunchukBtnImg);
	nunchukBtn.SetImageOver(&nunchukBtnImgOver);
	nunchukBtn.SetIcon(&nunchukBtnIcon);
	nunchukBtn.SetSoundOver(&btnSoundOver);
	nunchukBtn.SetSoundClick(&btnSoundClick);
	nunchukBtn.SetTrigger(trigA);
	nunchukBtn.SetTrigger(trig2);
	nunchukBtn.SetEffectGrow();

	GuiText wiiuproBtnTxt("Wii U Pro Controller", 22, (GXColor){0, 0, 0, 255});
	wiiuproBtnTxt.SetWrap(true, btnLargeOutline.GetWidth()-20);
	GuiImage wiiuproBtnImg(&btnLargeOutline);
	GuiImage wiiuproBtnImgOver(&btnLargeOutlineOver);
	GuiImage wiiuproBtnIcon(&iconWiiupro);
	GuiButton wiiuproBtn(btnLargeOutline.GetWidth(), btnLargeOutline.GetHeight());
	wiiuproBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	wiiuproBtn.SetPosition(200, 250);
	wiiuproBtn.SetLabel(&wiiuproBtnTxt);
	wiiuproBtn.SetImage(&wiiuproBtnImg);
	wiiuproBtn.SetImageOver(&wiiuproBtnImgOver);
	wiiuproBtn.SetIcon(&wiiuproBtnIcon);
	wiiuproBtn.SetSoundOver(&btnSoundOver);
	wiiuproBtn.SetSoundClick(&btnSoundClick);
	wiiuproBtn.SetTrigger(trigA);
	wiiuproBtn.SetTrigger(trig2);
	wiiuproBtn.SetEffectGrow();

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&titleTxt);
	w.Append(&subtitleTxt);

	w.Append(&gamecubeBtn);
#ifdef HW_RVL
	w.Append(&wiimoteBtn);

	if(mapMenuCtrlSNES == CTRL_PAD)
	{
		if(WiiDRC_Inited() && WiiDRC_Connected()) {
			gamecubeBtn.SetPosition(-200, 120);
			wiimoteBtn.SetPosition(0, 120);
			w.Append(&drcBtn);
		}
	
		w.Append(&classicBtn);
		w.Append(&nunchukBtn);
		w.Append(&wiiuproBtn);
	}
#endif
	w.Append(&backBtn);

	mainWindow->Append(&w);

	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		if(wiimoteBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_MAP;
			mapMenuCtrl = CTRLR_WIIMOTE;
		}
		else if(nunchukBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_MAP;
			mapMenuCtrl = CTRLR_NUNCHUK;
		}
		else if(classicBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_MAP;
			mapMenuCtrl = CTRLR_CLASSIC;
		}
		else if(wiiuproBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_MAP;
			mapMenuCtrl = CTRLR_WUPC;
		}
		else if(drcBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_MAP;
			mapMenuCtrl = CTRLR_WIIDRC;
		}
		else if(gamecubeBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_MAP;
			mapMenuCtrl = CTRLR_GCPAD;
		}
		else if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&w);
	return menu;
}

/****************************************************************************
 * ButtonMappingWindow
 ***************************************************************************/
static u32
ButtonMappingWindow()
{
	GuiWindow promptWindow(448,288);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	promptWindow.SetPosition(0, -10);
	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_png);
	GuiImage dialogBoxImg(&dialogBox);

	GuiText titleTxt("Button Mapping", 26, (GXColor){30, 136, 229, 255});
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,14);

	char msg[200];

	switch(mapMenuCtrl)
	{
		case CTRLR_GCPAD:
			#ifdef HW_RVL
			sprintf(msg, "Press any button on the GameCube Controller now. Press Home or the C-Stick in any direction to clear the existing mapping.");
			#else
			sprintf(msg, "Press any button on the GameCube Controller now. Press the C-Stick in any direction to clear the existing mapping.");
			#endif
			break;
		case CTRLR_WIIMOTE:
			sprintf(msg, "Press any button on the Wiimote now. Press Home to clear the existing mapping.");
			break;
		case CTRLR_CLASSIC:
			sprintf(msg, "Press any button on the Classic Controller now. Press Home to clear the existing mapping.");
			break;
		case CTRLR_WUPC:
			sprintf(msg, "Press any button on the Wii U Pro Controller now. Press Home to clear the existing mapping.");
			break;
		case CTRLR_WIIDRC:
			sprintf(msg, "Press any button on the Wii U GamePad now. Press Home to clear the existing mapping.");
			break;
		case CTRLR_NUNCHUK:
			sprintf(msg, "Press any button on the Wiimote or Nunchuk now. Press Home to clear the existing mapping.");
			break;
	}

	GuiText msgTxt(msg, 26, (GXColor){0, 0, 0, 255});
	msgTxt.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	msgTxt.SetPosition(0,-20);
	msgTxt.SetWrap(true, 430);

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&msgTxt);

	HaltGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(&promptWindow);
	mainWindow->ChangeFocus(&promptWindow);
	ResumeGui();

	u32 pressed = 0;

	buttonMappingCancelled = false;
	while(pressed == 0 && !buttonMappingCancelled)
	{
		usleep(THREAD_SLEEP);

		if(mapMenuCtrl == CTRLR_GCPAD)
		{
			pressed = userInput[0].pad.btns_d;

			if(userInput[0].pad.substickX < -70 ||
					userInput[0].pad.substickX > 70 ||
					userInput[0].pad.substickY < -70 ||
					userInput[0].pad.substickY > 70)
				pressed = WPAD_BUTTON_HOME;

			if(userInput[0].wpad->btns_d == WPAD_BUTTON_HOME)
				pressed = WPAD_BUTTON_HOME;

			if(userInput[0].wpad->btns_d & WPAD_CLASSIC_BUTTON_B ||
					userInput[0].wpad->btns_d & WPAD_BUTTON_B ||
					userInput[0].wpad->btns_d & WPAD_BUTTON_1 ||
					userInput[0].wiidrcdata.btns_d & WIIDRC_BUTTON_B)
				buttonMappingCancelled = true; 
		}
		else if(mapMenuCtrl == CTRLR_WIIDRC)
		{
			pressed = userInput[0].wiidrcdata.btns_d;

			if(userInput[0].wpad->btns_d & WPAD_CLASSIC_BUTTON_B ||
					userInput[0].wpad->btns_d & WPAD_BUTTON_B ||
					userInput[0].wpad->btns_d & WPAD_BUTTON_1 ||
					userInput[0].pad.btns_d & PAD_BUTTON_B)
				buttonMappingCancelled = true; 
		}
		else
		{
			pressed = userInput[0].wpad->btns_d;

			// always allow Home button to be pressed to clear the existing mapping
			if(pressed != WPAD_BUTTON_HOME)
			{
				switch(mapMenuCtrl)
				{
					case CTRLR_WIIMOTE:
						if(pressed > 0x1000)
							pressed = 0; // not a valid input
						if(userInput[0].pad.btns_d & PAD_BUTTON_B || 
								userInput[0].wiidrcdata.btns_d & WIIDRC_BUTTON_B ||
								userInput[0].wpad->btns_d & WPAD_CLASSIC_BUTTON_B)
							buttonMappingCancelled = true;
						break;

					case CTRLR_CLASSIC:
						if(userInput[0].wpad->exp.type != WPAD_EXP_CLASSIC && userInput[0].wpad->exp.classic.type < 2)
							pressed = 0; // not a valid input
						else if(pressed <= 0x1000)
							pressed = 0;
						else if(userInput[0].wpad->exp.type == WPAD_EXP_NUNCHUK)
							pressed = 0; // not a valid input (Nunchuk Z/C is assigned as Classic Controller Up/Left for some reason)
						if(userInput[0].pad.btns_d & PAD_BUTTON_B || 
								userInput[0].wiidrcdata.btns_d & WIIDRC_BUTTON_B ||
								userInput[0].wpad->btns_d & WPAD_BUTTON_B ||
								userInput[0].wpad->btns_d & WPAD_BUTTON_1)
							buttonMappingCancelled = true;
						break;

					case CTRLR_WUPC:
						if(userInput[0].wpad->exp.type != WPAD_EXP_CLASSIC && userInput[0].wpad->exp.classic.type == 2)
							pressed = 0; // not a valid input
						else if(pressed <= 0x1000)
							pressed = 0;
						if(userInput[0].pad.btns_d & PAD_BUTTON_B || 
								userInput[0].wiidrcdata.btns_d & WIIDRC_BUTTON_B ||
								userInput[0].wpad->btns_d & WPAD_BUTTON_B ||
								userInput[0].wpad->btns_d & WPAD_BUTTON_1)
							buttonMappingCancelled = true;
						break;

					case CTRLR_NUNCHUK:
						if(userInput[0].wpad->exp.type != WPAD_EXP_NUNCHUK)
							pressed = 0; // not a valid input
						if((userInput[0].wpad->exp.type != WPAD_EXP_NUNCHUK && userInput[0].wpad->btns_d & WPAD_BUTTON_B) ||
								(userInput[0].wpad->exp.type != WPAD_EXP_NUNCHUK && userInput[0].wpad->btns_d & WPAD_BUTTON_1) ||
								userInput[0].pad.btns_d & PAD_BUTTON_B || 
								userInput[0].wiidrcdata.btns_d & WIIDRC_BUTTON_B ||
								userInput[0].wpad->btns_d & WPAD_CLASSIC_BUTTON_B)
							buttonMappingCancelled = true;
						break;
				}
			}
		}
	}

	if(mapMenuCtrl == CTRLR_WIIDRC) {
		if(pressed == WIIDRC_BUTTON_HOME) {
			pressed = 0;
		}
	}
	else if(pressed == WPAD_BUTTON_HOME || pressed == WPAD_CLASSIC_BUTTON_HOME) {
		pressed = 0;
	}

	HaltGui();
	mainWindow->Remove(&promptWindow);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();

	return pressed;
}

static int MenuSettingsMappingsMap()
{
	int menu = MENU_NONE;
	int ret,i,j;
	bool firstRun = true;
	OptionList options;

	char menuTitle[100];
	char menuSubtitle[100];
	sprintf(menuTitle, "Game Settings - Button Mappings");

	GuiText titleTxt(menuTitle, 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,30);

	sprintf(menuSubtitle, "%s - %s", gettext(ctrlName[mapMenuCtrlSNES]), gettext(ctrlrName[mapMenuCtrl]));
	GuiText subtitleTxt(menuSubtitle, 20, (GXColor){43, 47, 54, 255});
	subtitleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	subtitleTxt.SetPosition(50,60);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData btnShortOutline(button_short_png);
	GuiImageData btnShortOutlineOver(button_short_over_png);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetEffectGrow();

	GuiText resetBtnTxt("Reset", 22, (GXColor){0, 0, 0, 255});
	GuiImage resetBtnImg(&btnShortOutline);
	GuiImage resetBtnImgOver(&btnShortOutlineOver);
	GuiButton resetBtn(btnShortOutline.GetWidth(), btnShortOutline.GetHeight());
	resetBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	resetBtn.SetPosition(260, -35);
	resetBtn.SetLabel(&resetBtnTxt);
	resetBtn.SetImage(&resetBtnImg);
	resetBtn.SetImageOver(&resetBtnImgOver);
	resetBtn.SetSoundOver(&btnSoundOver);
	resetBtn.SetSoundClick(&btnSoundClick);
	resetBtn.SetTrigger(trigA);
	resetBtn.SetTrigger(trig2);
	resetBtn.SetEffectGrow();

	i=0;

	switch(mapMenuCtrlSNES)
	{
		case CTRL_PAD:
			sprintf(options.name[i++], "A");
			sprintf(options.name[i++], "B");
			sprintf(options.name[i++], "X");
			sprintf(options.name[i++], "Y");
			sprintf(options.name[i++], "L");
			sprintf(options.name[i++], "R");
			sprintf(options.name[i++], "Start");
			sprintf(options.name[i++], "Select");
			sprintf(options.name[i++], "Up");
			sprintf(options.name[i++], "Down");
			sprintf(options.name[i++], "Left");
			sprintf(options.name[i++], "Right");
			options.length = i;
			break;
		case CTRL_SCOPE:
			sprintf(options.name[i++], "Fire");
			sprintf(options.name[i++], "Aim Offscreen");
			sprintf(options.name[i++], "Cursor");
			sprintf(options.name[i++], "Turbo On");
			sprintf(options.name[i++], "Turbo Off");
			sprintf(options.name[i++], "Pause");
			options.length = i;
			break;
		case CTRL_MOUSE:
			sprintf(options.name[i++], "Left Button");
			sprintf(options.name[i++], "Right Button");
			options.length = i;
			break;
		case CTRL_JUST:
			sprintf(options.name[i++], "Fire");
			sprintf(options.name[i++], "Aim Offscreen");
			sprintf(options.name[i++], "Start");
			options.length = i;
			break;
	};

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	optionBrowser.SetCol2Position(280);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	w.Append(&resetBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	mainWindow->Append(&subtitleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS_CTRL;
		}
		else if(resetBtn.GetState() == STATE_CLICKED)
		{
			resetBtn.ResetState();

			int choice = WindowPrompt(
				"Reset Mappings",
				"Are you sure that you want to reset your mappings?",
				"Yes",
				"No");

			if(choice == 1)
			{
				ResetControls(mapMenuCtrlSNES, mapMenuCtrl);
				firstRun = true;
			}
		}

		ret = optionBrowser.GetClickedOption();

		if(ret >= 0)
		{
			int buttonPressed = ButtonMappingWindow();

			if (!buttonMappingCancelled)
			{
				// get a button selection from user if the remap wasn't cancelled
				btnmap[mapMenuCtrlSNES][mapMenuCtrl][ret] = buttonPressed;
			}
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			for(i=0; i < options.length; i++)
			{
				for(j=0; j < ctrlr_def[mapMenuCtrl].num_btns; j++)
				{
					if(btnmap[mapMenuCtrlSNES][mapMenuCtrl][i] == 0)
					{
						options.value[i][0] = 0;
					}
					else if(btnmap[mapMenuCtrlSNES][mapMenuCtrl][i] ==
						ctrlr_def[mapMenuCtrl].map[j].btn)
					{
						if(strcmp(options.value[i], ctrlr_def[mapMenuCtrl].map[j].name) != 0)
							sprintf(options.value[i], ctrlr_def[mapMenuCtrl].map[j].name);
						break;
					}
				}
			}
			optionBrowser.TriggerUpdate();
		}
	}

	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	mainWindow->Remove(&subtitleTxt);
	return menu;
}

/****************************************************************************
 * MenuSettingsVideo
 ***************************************************************************/
static void ScreenZoomWindowUpdate(void * ptr, float h, float v)
{
	GuiButton * b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		GCSettings.zoomHor += h;
		GCSettings.zoomVert += v;

		char zoom[10];
		sprintf(zoom, "%.2f%%", GCSettings.zoomHor*100);
		settingText->SetText(zoom);
		sprintf(zoom, "%.2f%%", GCSettings.zoomVert*100);
		settingText2->SetText(zoom);
		b->ResetState();
	}
}

static void ScreenZoomWindowLeftClick(void * ptr) { ScreenZoomWindowUpdate(ptr, -0.01, 0); }
static void ScreenZoomWindowRightClick(void * ptr) { ScreenZoomWindowUpdate(ptr, +0.01, 0); }
static void ScreenZoomWindowUpClick(void * ptr) { ScreenZoomWindowUpdate(ptr, 0, +0.01); }
static void ScreenZoomWindowDownClick(void * ptr) { ScreenZoomWindowUpdate(ptr, 0, -0.01); }

static void ScreenZoomWindow()
{
	GuiWindow * w = new GuiWindow(200,200);
	w->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

	GuiTrigger trigLeft;
	trigLeft.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_LEFT | WPAD_CLASSIC_BUTTON_LEFT, PAD_BUTTON_LEFT, WIIDRC_BUTTON_LEFT);

	GuiTrigger trigRight;
	trigRight.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT, PAD_BUTTON_RIGHT, WIIDRC_BUTTON_RIGHT);

	GuiTrigger trigUp;
	trigUp.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_UP | WPAD_CLASSIC_BUTTON_UP, PAD_BUTTON_UP, WIIDRC_BUTTON_UP);

	GuiTrigger trigDown;
	trigDown.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_DOWN | WPAD_CLASSIC_BUTTON_DOWN, PAD_BUTTON_DOWN, WIIDRC_BUTTON_DOWN);

	GuiImageData arrowLeft(button_arrow_left_png);
	GuiImage arrowLeftImg(&arrowLeft);
	GuiImageData arrowLeftOver(button_arrow_left_over_png);
	GuiImage arrowLeftOverImg(&arrowLeftOver);
	GuiButton arrowLeftBtn(arrowLeft.GetWidth(), arrowLeft.GetHeight());
	arrowLeftBtn.SetImage(&arrowLeftImg);
	arrowLeftBtn.SetImageOver(&arrowLeftOverImg);
	arrowLeftBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowLeftBtn.SetPosition(50, 0);
	arrowLeftBtn.SetTrigger(trigA);
	arrowLeftBtn.SetTrigger(trig2);
	arrowLeftBtn.SetTrigger(&trigLeft);
	arrowLeftBtn.SetSelectable(false);
	arrowLeftBtn.SetUpdateCallback(ScreenZoomWindowLeftClick);

	GuiImageData arrowRight(button_arrow_right_png);
	GuiImage arrowRightImg(&arrowRight);
	GuiImageData arrowRightOver(button_arrow_right_over_png);
	GuiImage arrowRightOverImg(&arrowRightOver);
	GuiButton arrowRightBtn(arrowRight.GetWidth(), arrowRight.GetHeight());
	arrowRightBtn.SetImage(&arrowRightImg);
	arrowRightBtn.SetImageOver(&arrowRightOverImg);
	arrowRightBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowRightBtn.SetPosition(164, 0);
	arrowRightBtn.SetTrigger(trigA);
	arrowRightBtn.SetTrigger(trig2);
	arrowRightBtn.SetTrigger(&trigRight);
	arrowRightBtn.SetSelectable(false);
	arrowRightBtn.SetUpdateCallback(ScreenZoomWindowRightClick);

	GuiImageData arrowUp(button_arrow_up_png);
	GuiImage arrowUpImg(&arrowUp);
	GuiImageData arrowUpOver(button_arrow_up_over_png);
	GuiImage arrowUpOverImg(&arrowUpOver);
	GuiButton arrowUpBtn(arrowUp.GetWidth(), arrowUp.GetHeight());
	arrowUpBtn.SetImage(&arrowUpImg);
	arrowUpBtn.SetImageOver(&arrowUpOverImg);
	arrowUpBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowUpBtn.SetPosition(-76, -27);
	arrowUpBtn.SetTrigger(trigA);
	arrowUpBtn.SetTrigger(trig2);
	arrowUpBtn.SetTrigger(&trigUp);
	arrowUpBtn.SetSelectable(false);
	arrowUpBtn.SetUpdateCallback(ScreenZoomWindowUpClick);

	GuiImageData arrowDown(button_arrow_down_png);
	GuiImage arrowDownImg(&arrowDown);
	GuiImageData arrowDownOver(button_arrow_down_over_png);
	GuiImage arrowDownOverImg(&arrowDownOver);
	GuiButton arrowDownBtn(arrowDown.GetWidth(), arrowDown.GetHeight());
	arrowDownBtn.SetImage(&arrowDownImg);
	arrowDownBtn.SetImageOver(&arrowDownOverImg);
	arrowDownBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowDownBtn.SetPosition(-76, 27);
	arrowDownBtn.SetTrigger(trigA);
	arrowDownBtn.SetTrigger(trig2);
	arrowDownBtn.SetTrigger(&trigDown);
	arrowDownBtn.SetSelectable(false);
	arrowDownBtn.SetUpdateCallback(ScreenZoomWindowDownClick);

	GuiImageData screenPosition(screen_position_png);
	GuiImage screenPositionImg(&screenPosition);
	screenPositionImg.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	screenPositionImg.SetPosition(0, 0);

	settingText = new GuiText(NULL, 20, (GXColor){0, 0, 0, 255});
	settingText2 = new GuiText(NULL, 20, (GXColor){0, 0, 0, 255});
	char zoom[10];
	sprintf(zoom, "%.2f%%", GCSettings.zoomHor*100);
	settingText->SetText(zoom);
	settingText->SetPosition(108, 0);
	sprintf(zoom, "%.2f%%", GCSettings.zoomVert*100);
	settingText2->SetText(zoom);
	settingText2->SetPosition(-76, 0);

	float currentZoomHor = GCSettings.zoomHor;
	float currentZoomVert = GCSettings.zoomVert;

	w->Append(&arrowLeftBtn);
	w->Append(&arrowRightBtn);
	w->Append(&arrowUpBtn);
	w->Append(&arrowDownBtn);
	w->Append(&screenPositionImg);
	w->Append(settingText);
	w->Append(settingText2);

	if(!SettingWindow("Screen Zoom",w))
	{
		// undo changes
		GCSettings.zoomHor = currentZoomHor;
		GCSettings.zoomVert = currentZoomVert;
	}

	delete(w);
	delete(settingText);
	delete(settingText2);
}

static void ScreenPositionWindowUpdate(void * ptr, int x, int y)
{
	GuiButton * b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		GCSettings.xshift += x;
		GCSettings.yshift += y;

		if(!(GCSettings.xshift > -50 && GCSettings.xshift < 50))
			GCSettings.xshift = 0;
		if(!(GCSettings.yshift > -50 && GCSettings.yshift < 50))
			GCSettings.yshift = 0;

		char shift[10];
		sprintf(shift, "%hd, %hd", GCSettings.xshift, GCSettings.yshift);
		settingText->SetText(shift);
		b->ResetState();
	}
}

static void ScreenPositionWindowLeftClick(void * ptr) { ScreenPositionWindowUpdate(ptr, -1, 0); }
static void ScreenPositionWindowRightClick(void * ptr) { ScreenPositionWindowUpdate(ptr, +1, 0); }
static void ScreenPositionWindowUpClick(void * ptr) { ScreenPositionWindowUpdate(ptr, 0, -1); }
static void ScreenPositionWindowDownClick(void * ptr) { ScreenPositionWindowUpdate(ptr, 0, +1); }

static void ScreenPositionWindow()
{
	GuiWindow * w = new GuiWindow(150,150);
	w->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	w->SetPosition(0, -10);

	GuiTrigger trigLeft;
	trigLeft.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_LEFT | WPAD_CLASSIC_BUTTON_LEFT, PAD_BUTTON_LEFT, WIIDRC_BUTTON_LEFT);

	GuiTrigger trigRight;
	trigRight.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT, PAD_BUTTON_RIGHT, WIIDRC_BUTTON_RIGHT);

	GuiTrigger trigUp;
	trigUp.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_UP | WPAD_CLASSIC_BUTTON_UP, PAD_BUTTON_UP, WIIDRC_BUTTON_UP);

	GuiTrigger trigDown;
	trigDown.SetButtonOnlyInFocusTrigger(-1, WPAD_BUTTON_DOWN | WPAD_CLASSIC_BUTTON_DOWN, PAD_BUTTON_DOWN, WIIDRC_BUTTON_DOWN);

	GuiImageData arrowLeft(button_arrow_left_png);
	GuiImage arrowLeftImg(&arrowLeft);
	GuiImageData arrowLeftOver(button_arrow_left_over_png);
	GuiImage arrowLeftOverImg(&arrowLeftOver);
	GuiButton arrowLeftBtn(arrowLeft.GetWidth(), arrowLeft.GetHeight());
	arrowLeftBtn.SetImage(&arrowLeftImg);
	arrowLeftBtn.SetImageOver(&arrowLeftOverImg);
	arrowLeftBtn.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	arrowLeftBtn.SetTrigger(trigA);
	arrowLeftBtn.SetTrigger(trig2);
	arrowLeftBtn.SetTrigger(&trigLeft);
	arrowLeftBtn.SetSelectable(false);
	arrowLeftBtn.SetUpdateCallback(ScreenPositionWindowLeftClick);

	GuiImageData arrowRight(button_arrow_right_png);
	GuiImage arrowRightImg(&arrowRight);
	GuiImageData arrowRightOver(button_arrow_right_over_png);
	GuiImage arrowRightOverImg(&arrowRightOver);
	GuiButton arrowRightBtn(arrowRight.GetWidth(), arrowRight.GetHeight());
	arrowRightBtn.SetImage(&arrowRightImg);
	arrowRightBtn.SetImageOver(&arrowRightOverImg);
	arrowRightBtn.SetAlignment(ALIGN_RIGHT, ALIGN_MIDDLE);
	arrowRightBtn.SetTrigger(trigA);
	arrowRightBtn.SetTrigger(trig2);
	arrowRightBtn.SetTrigger(&trigRight);
	arrowRightBtn.SetSelectable(false);
	arrowRightBtn.SetUpdateCallback(ScreenPositionWindowRightClick);

	GuiImageData arrowUp(button_arrow_up_png);
	GuiImage arrowUpImg(&arrowUp);
	GuiImageData arrowUpOver(button_arrow_up_over_png);
	GuiImage arrowUpOverImg(&arrowUpOver);
	GuiButton arrowUpBtn(arrowUp.GetWidth(), arrowUp.GetHeight());
	arrowUpBtn.SetImage(&arrowUpImg);
	arrowUpBtn.SetImageOver(&arrowUpOverImg);
	arrowUpBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	arrowUpBtn.SetTrigger(trigA);
	arrowUpBtn.SetTrigger(trig2);
	arrowUpBtn.SetTrigger(&trigUp);
	arrowUpBtn.SetSelectable(false);
	arrowUpBtn.SetUpdateCallback(ScreenPositionWindowUpClick);

	GuiImageData arrowDown(button_arrow_down_png);
	GuiImage arrowDownImg(&arrowDown);
	GuiImageData arrowDownOver(button_arrow_down_over_png);
	GuiImage arrowDownOverImg(&arrowDownOver);
	GuiButton arrowDownBtn(arrowDown.GetWidth(), arrowDown.GetHeight());
	arrowDownBtn.SetImage(&arrowDownImg);
	arrowDownBtn.SetImageOver(&arrowDownOverImg);
	arrowDownBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	arrowDownBtn.SetTrigger(trigA);
	arrowDownBtn.SetTrigger(trig2);
	arrowDownBtn.SetTrigger(&trigDown);
	arrowDownBtn.SetSelectable(false);
	arrowDownBtn.SetUpdateCallback(ScreenPositionWindowDownClick);

	GuiImageData screenPosition(screen_position_png);
	GuiImage screenPositionImg(&screenPosition);
	screenPositionImg.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

	settingText = new GuiText(NULL, 20, (GXColor){0, 0, 0, 255});
	char shift[10];
	sprintf(shift, "%i, %i", GCSettings.xshift, GCSettings.yshift);
	settingText->SetText(shift);

	int currentX = GCSettings.xshift;
	int currentY = GCSettings.yshift;

	w->Append(&arrowLeftBtn);
	w->Append(&arrowRightBtn);
	w->Append(&arrowUpBtn);
	w->Append(&arrowDownBtn);
	w->Append(&screenPositionImg);
	w->Append(settingText);

	if(!SettingWindow("Screen Position",w))
	{
		// undo changes
		GCSettings.xshift = currentX;
		GCSettings.yshift = currentY;
	}

	delete(w);
	delete(settingText);
}

static int MenuSettingsOtherMappings()
{
	int menu = MENU_NONE;
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;

	sprintf(options.name[i++], "Turbo Mode");
	sprintf(options.name[i++], "Turbo Mode Button");
	sprintf(options.name[i++], "Menu Toggle");
	sprintf(options.name[i++], "Map YXBA to Right Stick");
	options.length = i;

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiText titleTxt("Game Settings - Button Mappings", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,30);

	GuiText subtitleTxt("Other Mappings", 20, (GXColor){43, 47, 54, 255});
	subtitleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	subtitleTxt.SetPosition(50,60);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetCol2Position(250);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	w.Append(&subtitleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				GCSettings.TurboModeEnabled ^= 1;
				break;

			case 1:
				GCSettings.TurboModeButton++;
				if (GCSettings.TurboModeButton > 14)
					GCSettings.TurboModeButton = 0;
				break;
			case 2:
				GCSettings.GamepadMenuToggle++;
				if (GCSettings.GamepadMenuToggle > 2)
					GCSettings.GamepadMenuToggle = 0;
				break;
			case 3:
				GCSettings.MapABXYRightStick ^= 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;
			sprintf (options.value[0], "%s", GCSettings.TurboModeEnabled == 1 ? "On" : "Off");

			switch(GCSettings.TurboModeButton)
			{
				case 0:
					sprintf (options.value[1], "Default (Right Stick)"); break;
				case 1:
					sprintf (options.value[1], "A"); break;
				case 2:
					sprintf (options.value[1], "B"); break;
				case 3:
					sprintf (options.value[1], "X"); break;
				case 4:
					sprintf (options.value[1], "Y"); break;
				case 5:
					sprintf (options.value[1], "L"); break;
				case 6:
					sprintf (options.value[1], "R"); break;
				case 7:
					sprintf (options.value[1], "ZL"); break;
				case 8:
					sprintf (options.value[1], "ZR"); break;
				case 9:
					sprintf (options.value[1], "Z"); break;
				case 10:
					sprintf (options.value[1], "C"); break;
				case 11:
					sprintf (options.value[1], "1"); break;
				case 12:
					sprintf (options.value[1], "2"); break;
				case 13:
					sprintf (options.value[1], "PLUS (+)"); break;
				case 14:
					sprintf (options.value[1], "MINUS (-)"); break;
			}

			switch(GCSettings.GamepadMenuToggle)
			{
				case 0:
					sprintf (options.value[2], "Default (All Enabled)"); break;
				case 1:
					sprintf (options.value[2], "Home / C-Stick Left"); break;
				case 2:
					sprintf (options.value[2], "Start+B+A / PLUS+1+2"); break;
			}

			sprintf (options.value[3], "%s", GCSettings.MapABXYRightStick == 1 ? "On" : "Off");

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS_MAPPINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	mainWindow->Remove(&subtitleTxt);
	return menu;
}

static int MenuSettingsVideo()
{
	int menu = MENU_NONE;
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;

	sprintf(options.name[i++], "Rendering");
	sprintf(options.name[i++], "Aspect Ratio");
	sprintf(options.name[i++], "Filtering");
	sprintf(options.name[i++], "Screen Zoom");
	sprintf(options.name[i++], "Screen Position");
	sprintf(options.name[i++], "Video Mode");
	sprintf(options.name[i++], "SNES Hi-Res Mode");
	sprintf(options.name[i++], "Frame Skipping");
	sprintf(options.name[i++], "Crosshair");
	sprintf(options.name[i++], "Show Framerate");
	sprintf(options.name[i++], "Show Local Time");
	options.length = i;

#ifdef HW_DOL
	options.name[2][0] = 0; // disable hq2x on GameCube
#endif

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiText titleTxt("Game Settings - Video", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetCol2Position(250);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				GCSettings.render++;
				if (GCSettings.render > 4)
					GCSettings.render = 0;
				break;

			case 1:
				GCSettings.widescreen ^= 1;
				break;

			case 2:
				GCSettings.FilterMethod++;
				if (GCSettings.FilterMethod >= NUM_FILTERS)
					GCSettings.FilterMethod = 0;
				break;

			case 3:
				ScreenZoomWindow();
				break;

			case 4:
				ScreenPositionWindow();
				break;

			case 5:
				GCSettings.videomode++;
				if(GCSettings.videomode > 5)
					GCSettings.videomode = 0;
				break;

			case 6:
				GCSettings.HiResolution ^= 1;
				break;

			case 7:
				GCSettings.FrameSkip ^= 1;
				break;

			case 8:
				GCSettings.crosshair ^= 1;
				break;

			case 9:
				GCSettings.ShowFrameRate ^= 1;
				break;

			case 10:
				GCSettings.ShowLocalTime ^= 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			if (GCSettings.render == 0)
				sprintf (options.value[0], "Original (240p)");
			else if (GCSettings.render == 1)
				sprintf (options.value[0], "Filtered");
			else if (GCSettings.render == 2)
				sprintf (options.value[0], "Unfiltered (Raw pixels)");
			else if (GCSettings.render == 3)
				sprintf (options.value[0], "Filtered (Soft)");
			else if (GCSettings.render == 4)
				sprintf (options.value[0], "Filtered (Sharp)");

			if(GCSettings.widescreen)
				sprintf (options.value[1], "16:9 correction");
			else
				sprintf (options.value[1], "4:3 (original)");
#ifdef HW_RVL
			sprintf (options.value[2], "%s", GetFilterName((RenderFilter)GCSettings.FilterMethod));
#endif
			sprintf (options.value[3], "%.2f%%, %.2f%%", GCSettings.zoomHor*100, GCSettings.zoomVert*100);
			sprintf (options.value[4], "%d, %d", GCSettings.xshift, GCSettings.yshift);

			switch(GCSettings.videomode)
			{
				case 0:
					sprintf (options.value[5], "Auto (Recommended)"); break;
				case 1:
					sprintf (options.value[5], "NTSC (480i)"); break;
				case 2:
					sprintf (options.value[5], "Progressive (480p)"); break;
				case 3:
					sprintf (options.value[5], "PAL (50Hz)"); break;
				case 4:
					sprintf (options.value[5], "PAL (60Hz)"); break;
				case 5:
					sprintf (options.value[5], "Progressive (576p)"); break;
			}
			sprintf (options.value[6], "%s", GCSettings.HiResolution == 1 ? "On" : "Off");
			sprintf (options.value[7], "%s", GCSettings.FrameSkip == 1 ? "On" : "Off");
			sprintf (options.value[8], "%s", GCSettings.crosshair == 1 ? "On" : "Off");
			sprintf (options.value[9], "%s", GCSettings.ShowFrameRate ? "On" : "Off");
			sprintf (options.value[10], "%s", GCSettings.ShowLocalTime ? "On" : "Off");

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	return menu;
}

/****************************************************************************
 * MenuSettingsAudio
 ***************************************************************************/
static int MenuSettingsAudio()
{
	int menu = MENU_NONE;
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;

	sprintf(options.name[i++], "Stereo Reverse");
	sprintf(options.name[i++], "Interpolation Filter");
	sprintf(options.name[i++], "Mute");
	options.length = i;

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiText titleTxt("Game Settings - Audio", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetCol2Position(250);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				GCSettings.ReverseStereo ^= 1;
				break;

			case 1:
				GCSettings.Interpolation++;
				if (GCSettings.Interpolation > 4) {
					GCSettings.Interpolation = 0;
				}
				switch(GCSettings.Interpolation)
				{
					case 0: Settings.InterpolationMethod = DSP_INTERPOLATION_GAUSSIAN; break;
					case 1: Settings.InterpolationMethod = DSP_INTERPOLATION_LINEAR; break;
					case 2: Settings.InterpolationMethod = DSP_INTERPOLATION_CUBIC; break;
					case 3: Settings.InterpolationMethod = DSP_INTERPOLATION_SINC; break;
					case 4: Settings.InterpolationMethod = DSP_INTERPOLATION_NONE; break;
				}
				break;
				S9xReset();

			case 2:
				GCSettings.MuteAudio ^= 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			sprintf (options.value[0], "%s", GCSettings.ReverseStereo == 1 ? "On" : "Off");

			switch(GCSettings.Interpolation)
			{
				case 0:
					sprintf (options.value[1], "Gaussian (Accurate)"); break;
				case 1:
					sprintf (options.value[1], "Linear"); break;
				case 2:
					sprintf (options.value[1], "Cubic"); break;
				case 3:
					sprintf (options.value[1], "Sinc"); break;
				case 4:
					sprintf (options.value[1], "None"); break;
			}

			sprintf (options.value[2], "%s", GCSettings.MuteAudio == 1 ? "On" : "Off");

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	return menu;
}

/****************************************************************************
 * MenuSettingsHacks
 ***************************************************************************/
static int MenuSettingsHacks()
{
	int menu = MENU_NONE;
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;

	sprintf(options.name[i++], "Super FX Overclock");
	sprintf(options.name[i++], "SNES CPU Overclock");
	sprintf(options.name[i++], "Sprites Per-Line Limit");
	sprintf(options.name[i++], "Satellaview BIOS");
	options.length = i;

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiText titleTxt("Game Settings - Emulator Hacks", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(50, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetCol2Position(250);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				#ifdef HW_RVL
				GCSettings.sfxOverclock++;
				if (GCSettings.sfxOverclock > 6) {
					GCSettings.sfxOverclock = 0;
				}
				#else
				GCSettings.sfxOverclock++;
				if (GCSettings.sfxOverclock > 3) {
					GCSettings.sfxOverclock = 0;
				}
				#endif
				switch(GCSettings.sfxOverclock)
				{
					case 0: Settings.SuperFXSpeedPerLine = 0.417 * 10.5e6; break;
					case 1: Settings.SuperFXSpeedPerLine = 0.417 * 20.5e6; break;
					case 2: Settings.SuperFXSpeedPerLine = 0.417 * 40.5e6; break;
					case 3: Settings.SuperFXSpeedPerLine = 0.417 * 60.5e6; break;
					case 4: Settings.SuperFXSpeedPerLine = 0.417 * 80.5e6; break;
					case 5: Settings.SuperFXSpeedPerLine = 0.417 * 100.5e6; break;
					case 6: Settings.SuperFXSpeedPerLine = 0.417 * 120.5e6; break;
				}
				S9xResetSuperFX();
				S9xReset();
				break;

			case 1:
				GCSettings.cpuOverclock++;
				if (GCSettings.cpuOverclock > 3) {
					GCSettings.cpuOverclock = 0;
				}
				switch(GCSettings.cpuOverclock)
				{
					case 0:
						Settings.OneClockCycle = 6;
						Settings.OneSlowClockCycle = 8;
						Settings.TwoClockCycles = 12;
						break;
					case 1:
						Settings.OneClockCycle = 6;
						Settings.OneSlowClockCycle = 6;
						Settings.TwoClockCycles = 12;
						break;
					case 2:
						Settings.OneClockCycle = 4;
						Settings.OneSlowClockCycle = 5;
						Settings.TwoClockCycles = 6;
						break;
					case 3:
						Settings.OneClockCycle = 3;
						Settings.OneSlowClockCycle = 3;
						Settings.TwoClockCycles = 3;
						break;
				}
				break;

			case 2:
				GCSettings.SpriteLimit ^= 1;
				break;

			case 3:
				GCSettings.Satellaview ^= 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			switch(GCSettings.sfxOverclock)
			{
				case 0:
					sprintf (options.value[0], "None"); break;
				case 1:
					sprintf (options.value[0], "20 MHz"); break;
				case 2:
					sprintf (options.value[0], "40 MHz"); break;
				case 3:
					sprintf (options.value[0], "60 MHz"); break;
				case 4:
					sprintf (options.value[0], "80 MHz"); break;
				case 5:
					sprintf (options.value[0], "100 MHz"); break;
				case 6:
					sprintf (options.value[0], "120 MHz"); break;
			}

			switch(GCSettings.cpuOverclock)
			{
				case 0:
					sprintf (options.value[1], "None"); break;
				case 1:
					sprintf (options.value[1], "Low"); break;
				case 2:
					sprintf (options.value[1], "Medium"); break;
				case 3:
					sprintf (options.value[1], "Max"); break;
			}

			sprintf (options.value[2], "%s", GCSettings.SpriteLimit == 1 ? "On" : "Off");

			sprintf (options.value[3], "%s", GCSettings.Satellaview == 1 ? "On" : "Off");

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESETTINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	return menu;
}

// A section row of the Settings screen (528x58): icon tile, name, chevron.
struct SettingsRow
{
	GuiImage img, imgOver, icon;
	GuiText label;
	GuiButton btn;

	SettingsRow(GuiImageData *bg, GuiImageData *bgOver, GuiImageData *tile, const char *text, int y)
		: img(bg), imgOver(bgOver), icon(tile), label(text, 22, colText), btn(bg->GetWidth(), bg->GetHeight())
	{
		btn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
		btn.SetPosition(0, y);
		btn.SetImage(&img);
		btn.SetImageOver(&imgOver);
		icon.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		icon.SetPosition(14, 0);
		btn.SetIcon(&icon);
		label.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		label.SetPosition(70, 0);
		label.SetMaxWidth(400);
		btn.SetLabel(&label);
		btn.SetTrigger(trigA);
		btn.SetTrigger(trig2);
	}
};

/****************************************************************************
 * MenuSettings
 ***************************************************************************/
static int MenuSettings()
{
	int menu = MENU_NONE;

	GuiText titleTxt("Settings", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_long_png);
	GuiImageData btnOutlineOver(button_long_over_png);
	// The four sections as rows: colored icon tile, name and a chevron.
	GuiImageData rowData(settings_row_png);
	GuiImageData rowOverData(settings_row_over_png);
	GuiImageData tileFile(settings_tile_file_png);
	GuiImageData tileMenu(settings_tile_menu_png);
	GuiImageData tileNetwork(settings_tile_network_png);
	GuiImageData tileCredits(settings_tile_credits_png);

	char savingLabel[128];
	// the section name, from the translated page title ("Settings - Saving & Loading"):
	// a one-character msgid such as "&" is not loaded from the language files
	const char *savingTitle = gettext("Settings - Saving & Loading");
	const char *savingName = strstr(savingTitle, " - ");
	snprintf(savingLabel, sizeof(savingLabel), "%s", savingName ? savingName + 3 : "Saving & Loading");

	SettingsRow savingRow(&rowData, &rowOverData, &tileFile, savingLabel, 104);
	SettingsRow menuRow(&rowData, &rowOverData, &tileMenu, "Menu", 168);
	SettingsRow networkRow(&rowData, &rowOverData, &tileNetwork, "Network", 232);
	SettingsRow creditsRow(&rowData, &rowOverData, &tileCredits, "Credits", 296);
	SettingsRow *rows[] = { &savingRow, &menuRow, &networkRow, &creditsRow };
	for(int i=0; i < 4; i++)
	{
		rows[i]->btn.SetSoundOver(&btnSoundOver);
		rows[i]->btn.SetSoundClick(&btnSoundClick);
	}
	GuiButton &savingBtn = savingRow.btn;
	GuiButton &menuBtn = menuRow.btn;
	GuiButton &networkBtn = networkRow.btn;
	GuiButton &creditsBtn = creditsRow.btn;
	creditsBtn.SetUpdateCallback(WindowCredits);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(90, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiText resetBtnTxt("Reset Settings", 22, (GXColor){0, 0, 0, 255});
	GuiImage resetBtnImg(&btnOutline);
	GuiImage resetBtnImgOver(&btnOutlineOver);
	GuiButton resetBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	resetBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	resetBtn.SetPosition(-90, -35);
	resetBtn.SetLabel(&resetBtnTxt);
	resetBtn.SetImage(&resetBtnImg);
	resetBtn.SetImageOver(&resetBtnImgOver);
	resetBtn.SetSoundOver(&btnSoundOver);
	resetBtn.SetSoundClick(&btnSoundClick);
	resetBtn.SetTrigger(trigA);
	resetBtn.SetTrigger(trig2);
	resetBtn.SetEffectGrow();

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&titleTxt);
	w.Append(&savingBtn);
	w.Append(&menuBtn);
	w.Append(&networkBtn);
	w.Append(&creditsBtn);
	w.Append(&backBtn);
	w.Append(&resetBtn);

	mainWindow->Append(&w);

	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		if(savingBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_SETTINGS_FILE;
		}
		else if(menuBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_SETTINGS_MENU;
		}
		else if(networkBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_SETTINGS_NETWORK;
		}
		else if(creditsBtn.GetState() == STATE_CLICKED)
		{
			showCredits = true;
			creditsBtn.SetState(STATE_SELECTED);
		}
		else if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_GAMESELECTION;
		}
		else if(resetBtn.GetState() == STATE_CLICKED)
		{
			resetBtn.ResetState();

			int choice = WindowPrompt(
				"Reset Settings",
				"Are you sure that you want to reset your settings?",
				"Yes",
				"No");

			if(choice == 1)
				DefaultSettings();
		}
	}

	HaltGui();
	mainWindow->Remove(&w);
	return menu;
}

/****************************************************************************
 * MenuSettingsFile
 ***************************************************************************/
static int MenuSettingsFile()
{
	int menu = MENU_NONE;
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	sprintf(options.name[i++], "Load Device");
	sprintf(options.name[i++], "Save Device");
	sprintf(options.name[i++], "Load Folder");
	sprintf(options.name[i++], "Save Folder");
	sprintf(options.name[i++], "Cheats Folder");
	sprintf(options.name[i++], "Screenshots Folder");
	sprintf(options.name[i++], "Covers Folder");
	sprintf(options.name[i++], "Artwork Folder");
	sprintf(options.name[i++], "Auto Load");
	sprintf(options.name[i++], "Auto Save");
	sprintf(options.name[i++], "Append 'Auto' to .SRM files");
	options.length = i;

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiText titleTxt("Settings - Saving & Loading", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_long_png);
	GuiImageData btnOutlineOver(button_long_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(90, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	optionBrowser.SetCol2Position(295);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				GCSettings.LoadMethod++;
				break;

			case 1:
				GCSettings.SaveMethod++;
				break;

			case 2:
				OnScreenKeyboard(GCSettings.LoadFolder, MAXPATHLEN);
				break;

			case 3:
				OnScreenKeyboard(GCSettings.SaveFolder, MAXPATHLEN);
				break;

			case 4:
				OnScreenKeyboard(GCSettings.CheatFolder, MAXPATHLEN);
				break;

			case 5:
				OnScreenKeyboard(GCSettings.ScreenshotsFolder, MAXPATHLEN);
				break;

			case 6:
				OnScreenKeyboard(GCSettings.CoverFolder, MAXPATHLEN);
				break;

			case 7:
				OnScreenKeyboard(GCSettings.ArtworkFolder, MAXPATHLEN);
				break;

			case 8:
				GCSettings.AutoLoad++;
				if (GCSettings.AutoLoad > 2)
					GCSettings.AutoLoad = 0;
				break;

			case 9:
				GCSettings.AutoSave++;
				if (GCSettings.AutoSave > 3)
					GCSettings.AutoSave = 0;
				break;

			case 10:
				GCSettings.AppendAuto++;
				if (GCSettings.AppendAuto > 1)
					GCSettings.AppendAuto = 0;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			// Some load/save methods are not implemented - here's where we skip them.
			// They need to be skipped in the order they were enumerated.

			// No SD/USB ports on GameCube
			#ifdef HW_DOL
			if(GCSettings.LoadMethod == DEVICE_SD)
				GCSettings.LoadMethod++;
			if(GCSettings.SaveMethod == DEVICE_SD)
				GCSettings.SaveMethod++;
			if(GCSettings.LoadMethod == DEVICE_USB)
				GCSettings.LoadMethod++;
			if(GCSettings.SaveMethod == DEVICE_USB)
				GCSettings.SaveMethod++;
			#endif

			// Saving to DVD is impossible
			if(GCSettings.SaveMethod == DEVICE_DVD)
				GCSettings.SaveMethod++;

			// Don't allow SD Gecko on Wii
			#ifdef HW_RVL
			if(GCSettings.LoadMethod == DEVICE_SD_SLOTA)
				GCSettings.LoadMethod++;
			if(GCSettings.SaveMethod == DEVICE_SD_SLOTA)
				GCSettings.SaveMethod++;
			if(GCSettings.LoadMethod == DEVICE_SD_SLOTB)
				GCSettings.LoadMethod++;
			if(GCSettings.SaveMethod == DEVICE_SD_SLOTB)
				GCSettings.SaveMethod++;
			if(GCSettings.LoadMethod == DEVICE_SD_PORT2)
				GCSettings.LoadMethod++;
			if(GCSettings.SaveMethod == DEVICE_SD_PORT2)
				GCSettings.SaveMethod++;
			#endif

			// correct load/save methods out of bounds
			if(GCSettings.LoadMethod > 7)
				GCSettings.LoadMethod = 0;
			if(GCSettings.SaveMethod > 7)
				GCSettings.SaveMethod = 0;

			if (GCSettings.LoadMethod == DEVICE_AUTO) sprintf (options.value[0],"Auto Detect");
			else if (GCSettings.LoadMethod == DEVICE_SD) sprintf (options.value[0],"SD");
			else if (GCSettings.LoadMethod == DEVICE_USB) sprintf (options.value[0],"USB");
			else if (GCSettings.LoadMethod == DEVICE_DVD) sprintf (options.value[0],"DVD");
			else if (GCSettings.LoadMethod == DEVICE_SMB) sprintf (options.value[0],"Network");
			else if (GCSettings.LoadMethod == DEVICE_SD_SLOTA) sprintf (options.value[0],"SD Gecko Slot A");
			else if (GCSettings.LoadMethod == DEVICE_SD_SLOTB) sprintf (options.value[0],"SD Gecko Slot B");
			else if (GCSettings.LoadMethod == DEVICE_SD_PORT2) sprintf (options.value[0],"SD in SP2");

			if (GCSettings.SaveMethod == DEVICE_AUTO) sprintf (options.value[1],"Auto Detect");
			else if (GCSettings.SaveMethod == DEVICE_SD) sprintf (options.value[1],"SD");
			else if (GCSettings.SaveMethod == DEVICE_USB) sprintf (options.value[1],"USB");
			else if (GCSettings.SaveMethod == DEVICE_SMB) sprintf (options.value[1],"Network");
			else if (GCSettings.SaveMethod == DEVICE_SD_SLOTA) sprintf (options.value[1],"SD Gecko Slot A");
			else if (GCSettings.SaveMethod == DEVICE_SD_SLOTB) sprintf (options.value[1],"SD Gecko Slot B");
			else if (GCSettings.SaveMethod == DEVICE_SD_PORT2) sprintf (options.value[1],"SD in SP2");

			snprintf (options.value[2], 35, "%s", GCSettings.LoadFolder);
			snprintf (options.value[3], 35, "%s", GCSettings.SaveFolder);
			snprintf (options.value[4], 35, "%s", GCSettings.CheatFolder);
			snprintf (options.value[5], 35, "%s", GCSettings.ScreenshotsFolder);
			snprintf (options.value[6], 35, "%s", GCSettings.CoverFolder);
			snprintf (options.value[7], 35, "%s", GCSettings.ArtworkFolder);

			if (GCSettings.AutoLoad == 0) sprintf (options.value[8],"Off");
			else if (GCSettings.AutoLoad == 1) sprintf (options.value[8],"SRAM");
			else if (GCSettings.AutoLoad == 2) sprintf (options.value[8],"Snapshot");

			if (GCSettings.AutoSave == 0) sprintf (options.value[9],"Off");
			else if (GCSettings.AutoSave == 1) sprintf (options.value[9],"SRAM");
			else if (GCSettings.AutoSave == 2) sprintf (options.value[9],"Snapshot");
			else if (GCSettings.AutoSave == 3) sprintf (options.value[9],"Both");

			if (GCSettings.AppendAuto == 0) sprintf (options.value[10], "Off");
			else if (GCSettings.AppendAuto == 1) sprintf (options.value[10], "On");

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_SETTINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	return menu;
}

/****************************************************************************
 * MenuSettingsMenu
 ***************************************************************************/
static int MenuSettingsMenu()
{
	int menu = MENU_NONE;
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	currentLanguage = GCSettings.language;

	sprintf(options.name[i++], "Exit Action");
	sprintf(options.name[i++], "Wiimote Orientation");
	sprintf(options.name[i++], "Menu Music Volume");
	sprintf(options.name[i++], "Menu Effects Volume");
	sprintf(options.name[i++], "Satellaview BIOS");
	sprintf(options.name[i++], "Language");
	sprintf(options.name[i++], "Preview Image");
	sprintf(options.name[i++], "Hide New SRAM button");
	sprintf(options.name[i++], "Display Virtual Memory");
	sprintf(options.name[i++], "Menu Layout");
	sprintf(options.name[i++], "Game Details");
	options.length = i;

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiText titleTxt("Settings - Menu", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_long_png);
	GuiImageData btnOutlineOver(button_long_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(90, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	optionBrowser.SetCol2Position(275);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				GCSettings.ExitAction++;
				if(GCSettings.ExitAction > 3)
					GCSettings.ExitAction = 0;
				break;
			case 1:
				GCSettings.WiimoteOrientation ^= 1;
				break;
			case 2:
				GCSettings.MusicVolume += 10;
				if(GCSettings.MusicVolume > 100)
					GCSettings.MusicVolume = 0;
				bgMusic->SetVolume(GCSettings.MusicVolume);
				break;
			case 3:
				GCSettings.SFXVolume += 10;
				if(GCSettings.SFXVolume > 100)
					GCSettings.SFXVolume = 0;
				break;
			case 4:
				GCSettings.Satellaview ^= 1;
				break;
			case 5:
				GCSettings.language++;
				
				if(GCSettings.language == LANG_TRAD_CHINESE) // skip (not supported)
					GCSettings.language = LANG_KOREAN;

				else if(GCSettings.language >= LANG_LENGTH)
					GCSettings.language = LANG_JAPANESE;
				break;
			case 6:
				GCSettings.PreviewImage++;
				if(GCSettings.PreviewImage > 2)
					GCSettings.PreviewImage = 0;
				break;
			case 7:
				GCSettings.HideSRAMSaving ^= 1;
				break;
			case 9:
				GCSettings.MenuLayout = (GCSettings.MenuLayout + 1) % MENU_LAYOUT_COUNT;
				break;
			case 10:
				GCSettings.GameDetails ^= 1;
				break;
			case 8:
				GCSettings.DisplayVM ^= 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			#ifdef HW_RVL
			if (GCSettings.ExitAction == 1)
				sprintf (options.value[0], "Return to Wii Menu");
			else if (GCSettings.ExitAction == 2)
				sprintf (options.value[0], "Power Off Wii");
			else if (GCSettings.ExitAction == 3)
				sprintf (options.value[0], "Return to Loader");
			else
				sprintf (options.value[0], "Auto");
			#else // GameCube
			if(GCSettings.ExitAction > 1)
				GCSettings.ExitAction = 0;
			if (GCSettings.ExitAction == 0)
				sprintf (options.value[0], "Return to Loader");
			else
				sprintf (options.value[0], "Reboot");

			options.name[1][0] = 0; // Wiimote
			options.name[2][0] = 0; // Music
			options.name[3][0] = 0; // Sound Effects
			#endif

			if (GCSettings.WiimoteOrientation == 0)
				sprintf (options.value[1], "Vertical");
			else if (GCSettings.WiimoteOrientation == 1)
				sprintf (options.value[1], "Horizontal");

			if(GCSettings.MusicVolume > 0)
				sprintf(options.value[2], "%d%%", GCSettings.MusicVolume);
			else
				sprintf(options.value[2], "Mute");

			if(GCSettings.SFXVolume > 0)
				sprintf(options.value[3], "%d%%", GCSettings.SFXVolume);
			else
				sprintf(options.value[3], "Mute");

			sprintf (options.value[4], "%s", GCSettings.Satellaview == 1 ? "On" : "Off");

			switch(GCSettings.language)
			{
				case LANG_JAPANESE:		sprintf(options.value[5], "Japanese"); break;
				case LANG_ENGLISH:		sprintf(options.value[5], "English"); break;
				case LANG_GERMAN:		sprintf(options.value[5], "German"); break;
				case LANG_FRENCH:		sprintf(options.value[5], "French"); break;
				case LANG_SPANISH:		sprintf(options.value[5], "Spanish"); break;
				case LANG_ITALIAN:		sprintf(options.value[5], "Italian"); break;
				case LANG_DUTCH:		sprintf(options.value[5], "Dutch"); break;
				case LANG_SIMP_CHINESE:	sprintf(options.value[5], "Chinese (Simplified)"); break;
				case LANG_TRAD_CHINESE:	sprintf(options.value[5], "Chinese (Traditional)"); break;
				case LANG_KOREAN:		sprintf(options.value[5], "Korean"); break;
				case LANG_PORTUGUESE:	sprintf(options.value[5], "Portuguese"); break;
				case LANG_BRAZILIAN_PORTUGUESE: sprintf(options.value[5], "Brazilian Portuguese"); break;
				case LANG_CATALAN:		sprintf(options.value[5], "Catalan"); break;
				case LANG_TURKISH:		sprintf(options.value[5], "Turkish"); break;
			}

			switch(GCSettings.PreviewImage)
			{
				case 0:
					sprintf(options.value[6], "Screenshots");
					break; 
				case 1:
					sprintf(options.value[6], "Covers");
					break; 
				case 2:
					sprintf(options.value[6], "Artwork");
					break;
			}

			if (GCSettings.HideSRAMSaving == 1)
				sprintf (options.value[7], "On");
			else
				sprintf (options.value[7], "Off");

			if (GCSettings.DisplayVM == 1)
				sprintf (options.value[8], "Enabled");
			else
				sprintf (options.value[8], "Disabled");

			if (GCSettings.MenuLayout == MENU_LAYOUT_CONSOLE)
				sprintf (options.value[9], "Console");
			else if (GCSettings.MenuLayout == MENU_LAYOUT_CLASSIC)
				sprintf (options.value[9], "Classic");
			else
				sprintf (options.value[9], "Sidebar");

			sprintf (options.value[10], "%s", GCSettings.GameDetails ? "On" : "Off");

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_SETTINGS;
		}
	}
	ChangeLanguage();
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	return menu;
}

/****************************************************************************
 * MenuSettingsNetwork
 ***************************************************************************/

static int MenuSettingsNetwork()
{
	int menu = MENU_NONE;
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	sprintf(options.name[i++], "RetroAchievements");
	sprintf(options.name[i++], "RetroAchievements Account");
	sprintf(options.name[i++], "Connect at start");
	sprintf(options.name[i++], "SMB Share IP");
	sprintf(options.name[i++], "SMB Share Name");
	sprintf(options.name[i++], "SMB Share Username");
	sprintf(options.name[i++], "SMB Share Password");
	options.length = i;

	for(i=0; i < options.length; i++)
		options.value[i][0] = 0;

	GuiText titleTxt("Settings - Network", 26, (GXColor){43, 47, 54, 255});
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(50,50);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData btnOutline(button_long_png);
	GuiImageData btnOutlineOver(button_long_over_png);

	GuiTrigger trigB;
	GuiTrigger trig1;
	trigB.SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
	trig1.SetButtonOnlyTrigger(-1, WPAD_BUTTON_1, 0, 0);

	GuiText backBtnTxt("Go Back", 22, (GXColor){0, 0, 0, 255});
	GuiImage backBtnImg(&btnOutline);
	GuiImage backBtnImgOver(&btnOutlineOver);
	GuiButton backBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	backBtn.SetPosition(90, -35);
	backBtn.SetLabel(&backBtnTxt);
	backBtn.SetImage(&backBtnImg);
	backBtn.SetImageOver(&backBtnImgOver);
	backBtn.SetSoundOver(&btnSoundOver);
	backBtn.SetSoundClick(&btnSoundClick);
	backBtn.SetTrigger(trigA);
	backBtn.SetTrigger(trig2);
	backBtn.SetTrigger(&trigB);
	backBtn.SetTrigger(&trig1);
	backBtn.SetEffectGrow();

	GuiOptionBrowser optionBrowser(552, 248, &options);
	optionBrowser.SetPosition(0, 108);
	optionBrowser.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	optionBrowser.SetCol2Position(310);

	HaltGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menu == MENU_NONE)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				GCSettings.RAEnabled ^= 1;
				break;

			case 1:
				if(RA_LoggedIn())
				{
					char question[96];
					snprintf(question, sizeof(question), gettext("Log out %s?"), GCSettings.RAUser);
					if(WindowPrompt("RetroAchievements", question, "Log out", "Cancel"))
						RA_Logout();
				}
				else
				{
					char raUser[32] = "", raPass[64] = "";
					OnScreenKeyboard(raUser, sizeof(raUser) - 1);
					if(raUser[0])
					{
						OnScreenKeyboard(raPass, sizeof(raPass) - 1, true);
						if(raPass[0])
							RA_LoginPassword(raUser, raPass);
					}
					memset(raPass, 0, sizeof(raPass));   // the password is not kept
				}
				break;

			case 2:
				GCSettings.NetAuto ^= 1;
				break;

			case 3:
				OnScreenKeyboard(GCSettings.smbip, 80);
				break;

			case 4:
				OnScreenKeyboard(GCSettings.smbshare, 20);
				break;

			case 5:
				OnScreenKeyboard(GCSettings.smbuser, 20);
				break;

			case 6:
				OnScreenKeyboard(GCSettings.smbpwd, 20);
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;
			snprintf (options.value[0], 19, "%s", GCSettings.RAEnabled ? "On" : "Off");
			snprintf (options.value[1], 31, "%s", RA_LoggedIn() ? GCSettings.RAUser : "Not logged in");
			snprintf (options.value[2], 19, "%s", GCSettings.NetAuto ? "On" : "Off");
			snprintf (options.value[3], 25, "%s", GCSettings.smbip);
			snprintf (options.value[4], 19, "%s", GCSettings.smbshare);
			snprintf (options.value[5], 19, "%s", GCSettings.smbuser);
			snprintf (options.value[6], 19, "%s", GCSettings.smbpwd);
			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			menu = MENU_SETTINGS;
		}
	}
	HaltGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	CloseShare();
	return menu;
}

/****************************************************************************
 * MainMenu
 ***************************************************************************/
void
MainMenu (int menu)
{
	static bool firstRun = true;
	int currentMenu = menu;
	lastMenu = MENU_NONE;

	if(firstRun)
	{
		#ifdef HW_RVL
		pointer[0] = new GuiImageData(player1_point_png);
		pointer[1] = new GuiImageData(player2_point_png);
		pointer[2] = new GuiImageData(player3_point_png);
		pointer[3] = new GuiImageData(player4_point_png);
		#endif

		trigA = new GuiTrigger;
		trigA->SetSimpleTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, WIIDRC_BUTTON_A);
		trig2 = new GuiTrigger;
		trig2->SetSimpleTrigger(-1, WPAD_BUTTON_2, 0, 0);
	}

	mainWindow = new GuiWindow(screenwidth, screenheight);

	if(menu == MENU_GAME)
	{
		gameScreen = new GuiImageData(gameScreenPng);
		gameScreenImg = new GuiImage(gameScreen);
		gameScreenImg->SetAlpha(192);
		gameScreenImg->ColorStripe(30);
		gameScreenImg->SetScaleX(screenwidth/(float)vmode->fbWidth);
		gameScreenImg->SetScaleY(screenheight/(float)vmode->efbHeight);
	}
	else
	{
		gameScreenImg = new GuiImage(screenwidth, screenheight, (GXColor){238, 241, 245, 255});
		gameScreenImg->ColorStripe(0);
	}

	mainWindow->Append(gameScreenImg);

	GuiSound btnSoundOver(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	GuiSound btnSoundClick(button_click_pcm, button_click_pcm_size, SOUND_PCM);
	GuiImageData bgTop(bg_top_png);
	bgTopImg = new GuiImage(&bgTop);
	GuiImageData bgBottom(bg_bottom_png);
	bgBottomImg = new GuiImage(&bgBottom);
	bgBottomImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	GuiImageData logo(logo_png);
	GuiImage logoImg(&logo);
	GuiImageData logoOver(logo_over_png);
	GuiImage logoImgOver(&logoOver);
	// version on the "Snes9x" line of the logo, right-aligned
	GuiText logoTxt(APPVERSION, 14, (GXColor){120, 128, 140, 255});
	logoTxt.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	logoTxt.SetPosition(-2, 8);
	btnLogo = new GuiButton(logoImg.GetWidth(), logoImg.GetHeight());
	btnLogo->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	btnLogo->SetPosition(-50, 24);
	btnLogo->SetImage(&logoImg);
	btnLogo->SetImageOver(&logoImgOver);
	btnLogo->SetLabel(&logoTxt);
	btnLogo->SetSoundOver(&btnSoundOver);
	btnLogo->SetSoundClick(&btnSoundClick);
	btnLogo->SetTrigger(trigA);
	btnLogo->SetTrigger(trig2);
	btnLogo->SetUpdateCallback(WindowCredits);

	mainWindow->Append(bgTopImg);
	mainWindow->Append(bgBottomImg);
	mainWindow->Append(btnLogo);

	if(currentMenu == MENU_GAMESELECTION)
		ResumeGui();

	if(firstRun) {
		if(!LoadPrefs())
			SavePrefs(SILENT);
#ifdef HW_RVL
		LoadFallbackFonts();
#endif
	}

#ifdef HW_RVL
	if(firstRun)
	{
		u32 ios = IOS_GetVersion();

		if(!SupportedIOS(ios))
			ErrorPrompt("The current IOS is unsupported. Functionality and/or stability may be adversely affected.");
		else if(!SaneIOS(ios))
			ErrorPrompt("The current IOS has been altered (fake-signed). Functionality and/or stability may be adversely affected.");
	}
#endif

	#ifndef NO_SOUND
	if(firstRun) {
		bgMusic = new GuiSound(bg_music, bg_music_size, SOUND_OGG);
		bgMusic->SetVolume(GCSettings.MusicVolume);
		bgMusic->SetLoop(true);
		enterSound = new GuiSound(enter_ogg, enter_ogg_size, SOUND_OGG);
		enterSound->SetVolume(GCSettings.SFXVolume);
		exitSound = new GuiSound(exit_ogg, exit_ogg_size, SOUND_OGG);
		exitSound->SetVolume(GCSettings.SFXVolume);
	}

	if(currentMenu == MENU_GAMESELECTION)
		bgMusic->Play(); // startup music
	#endif

	firstRun = false;

	while(currentMenu != MENU_EXIT || SNESROMSize <= 0)
	{
		switch (currentMenu)
		{
			case MENU_GAMESELECTION:
				currentMenu = MenuGameSelection();
				break;
			case MENU_GAME:
				currentMenu = MenuGame();
				break;
			case MENU_GAME_LOAD:
				currentMenu = MenuGameSaves(0);
				break;
			case MENU_GAME_SAVE:
				currentMenu = MenuGameSaves(1);
				break;
			case MENU_GAME_DELETE:
				currentMenu = MenuGameSaves(2);
				break;	
			case MENU_GAMESETTINGS:
				currentMenu = MenuGameSettings();
				break;
			case MENU_GAMESETTINGS_MAPPINGS:
				currentMenu = MenuSettingsMappings();
				break;
			case MENU_GAMESETTINGS_MAPPINGS_CTRL:
				currentMenu = MenuSettingsMappingsController();
				break;
			case MENU_GAMESETTINGS_MAPPINGS_OTHER:
				currentMenu = MenuSettingsOtherMappings();
				break;
			case MENU_GAMESETTINGS_MAPPINGS_MAP:
				currentMenu = MenuSettingsMappingsMap();
				break;
			case MENU_GAMESETTINGS_VIDEO:
				currentMenu = MenuSettingsVideo();
				break;
			case MENU_GAMESETTINGS_AUDIO:
				currentMenu = MenuSettingsAudio();
				break;
			case MENU_GAMESETTINGS_CHEATS:
				currentMenu = MenuGameCheats();
				break;
			case MENU_GAMESETTINGS_HACKS:
				currentMenu = MenuSettingsHacks();
				break;
			case MENU_SETTINGS:
				currentMenu = MenuSettings();
				break;
			case MENU_SETTINGS_FILE:
				currentMenu = MenuSettingsFile();
				break;
			case MENU_SETTINGS_MENU:
				currentMenu = MenuSettingsMenu();
				break;
			case MENU_SETTINGS_NETWORK:
				currentMenu = MenuSettingsNetwork();
				break;
			default: // unrecognized menu
				currentMenu = MenuGameSelection();
				break;
		}
		lastMenu = currentMenu;
		if (btnLogo->GetState() == STATE_CLICKED)
		{
			showCredits = true;
			btnLogo->ResetState();
		}
		usleep(THREAD_SLEEP);
	}

	CancelAction();
	HaltGui();

	delete btnLogo;
	delete gameScreenImg;
	delete bgTopImg;
	delete bgBottomImg;
	delete mainWindow;

	mainWindow = NULL;

	if(gameScreen)
		delete gameScreen;

	ClearScreenshot();

	// wait for keys to be depressed
	while(MenuRequested())
	{
		UpdatePads();
		usleep(THREAD_SLEEP);
	}
}
