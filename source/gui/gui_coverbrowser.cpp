/****************************************************************************
 * Snes9x RX
 *
 * gui_coverbrowser.cpp
 *
 * Horizontal row of game covers, for the Console menu layout. Same browser
 * state as GuiFileBrowser (browser / browserList), so folders, paging and the
 * background directory parsing work the same way.
 *
 * Covers are decoded by the menu on the main thread (NeedsCover/SetCover):
 * Update() runs on the GUI thread, whose 8 KB stack is too small for file I/O.
 ***************************************************************************/

#include "gui.h"
#include "../filebrowser.h"

#define CARD_W     168   // a slot: the widest card (square, wide)
#define CARD_H     190
#define CARD_GAP   8
#define ARROW_W    32
#define COVER_MAXW 124.0f   // in the tall card (136x188)
#define COVER_MAXH 176.0f

GuiCoverBrowser::GuiCoverBrowser(int w, int h)
{
	width = w;
	height = h;
	numEntries = 0;
	selectedItem = 0;
	selectable = true;
	listChanged = true;
	focus = 0;

	trigA = new GuiTrigger;
	trigA->SetSimpleTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, WIIDRC_BUTTON_A);
	trig2 = new GuiTrigger;
	trig2->SetSimpleTrigger(-1, WPAD_BUTTON_2, 0, 0);
	trigHeldA = new GuiTrigger;
	trigHeldA->SetHeldTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, WIIDRC_BUTTON_A);

	btnSoundOver = new GuiSound(button_over_pcm, button_over_pcm_size, SOUND_PCM);
	btnSoundClick = new GuiSound(button_click_pcm, button_click_pcm_size, SOUND_PCM);

	card = new GuiImageData(cover_card_png);
	cardOver = new GuiImageData(cover_card_over_png);
	cardShape[SHAPE_TALL] = card;
	cardShapeOver[SHAPE_TALL] = cardOver;
	cardShape[SHAPE_SQUARE] = new GuiImageData(cover_card_square_png);
	cardShapeOver[SHAPE_SQUARE] = new GuiImageData(cover_card_square_over_png);
	cardShape[SHAPE_WIDE] = new GuiImageData(cover_card_wide_png);
	cardShapeOver[SHAPE_WIDE] = new GuiImageData(cover_card_wide_over_png);
	placeholder = new GuiImageData(cover_placeholder_png);
	folder = new GuiImageData(cover_folder_png);

	arrowLeft = new GuiImageData(button_arrow_left_png);
	arrowLeftOver = new GuiImageData(button_arrow_left_over_png);
	arrowRight = new GuiImageData(button_arrow_right_png);
	arrowRightOver = new GuiImageData(button_arrow_right_over_png);
	arrowLeftImg = new GuiImage(arrowLeft);
	arrowLeftOverImg = new GuiImage(arrowLeftOver);
	arrowRightImg = new GuiImage(arrowRight);
	arrowRightOverImg = new GuiImage(arrowRightOver);

	arrowLeftBtn = new GuiButton(arrowLeftImg->GetWidth(), arrowLeftImg->GetHeight());
	arrowLeftBtn->SetParent(this);
	arrowLeftBtn->SetImage(arrowLeftImg);
	arrowLeftBtn->SetImageOver(arrowLeftOverImg);
	arrowLeftBtn->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	arrowLeftBtn->SetSelectable(false);
	arrowLeftBtn->SetTrigger(trigA);
	arrowLeftBtn->SetSoundOver(btnSoundOver);
	arrowLeftBtn->SetSoundClick(btnSoundClick);

	arrowRightBtn = new GuiButton(arrowRightImg->GetWidth(), arrowRightImg->GetHeight());
	arrowRightBtn->SetParent(this);
	arrowRightBtn->SetImage(arrowRightImg);
	arrowRightBtn->SetImageOver(arrowRightOverImg);
	arrowRightBtn->SetAlignment(ALIGN_RIGHT, ALIGN_MIDDLE);
	arrowRightBtn->SetSelectable(false);
	arrowRightBtn->SetTrigger(trigA);
	arrowRightBtn->SetSoundOver(btnSoundOver);
	arrowRightBtn->SetSoundClick(btnSoundClick);

	int rowWidth = COVER_PAGESIZE * CARD_W + (COVER_PAGESIZE - 1) * CARD_GAP;
	int x0 = (w - rowWidth) / 2;

	for(int i=0; i < COVER_PAGESIZE; ++i)
	{
		cardImg[i] = new GuiImage(card);
		cardOverImg[i] = new GuiImage(cardOver);
		// shorter cards (square, wide covers) stay centred on the row
		cardImg[i]->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
		cardOverImg[i]->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

		coverImg[i] = new GuiImage(placeholder);
		coverImg[i]->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

		coverTxt[i] = new GuiText(NULL, 16, (GXColor){43, 47, 54, 255});
		coverTxt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
		coverTxt[i]->SetPosition(0, -12);
		coverTxt[i]->SetWrap(true, 136 - 18, 2);   // inside the tall card

		coverIndex[i] = -1;

		coverList[i] = new GuiButton(CARD_W, CARD_H);
		coverList[i]->SetParent(this);
		coverList[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		coverList[i]->SetPosition(x0 + i * (CARD_W + CARD_GAP), 0);
		coverList[i]->SetImage(cardImg[i]);
		coverList[i]->SetImageOver(cardOverImg[i]);
		coverList[i]->SetIcon(coverImg[i]);
		coverList[i]->SetLabel(coverTxt[i]);
		coverList[i]->SetTrigger(trigA);
		coverList[i]->SetTrigger(trig2);
		coverList[i]->SetSoundOver(btnSoundOver);
		coverList[i]->SetSoundClick(btnSoundClick);
		coverList[i]->SetEffectGrow();
	}
}

GuiCoverBrowser::~GuiCoverBrowser()
{
	delete arrowLeftBtn;
	delete arrowRightBtn;
	delete arrowLeftImg;
	delete arrowLeftOverImg;
	delete arrowRightImg;
	delete arrowRightOverImg;
	delete arrowLeft;
	delete arrowLeftOver;
	delete arrowRight;
	delete arrowRightOver;

	for(int i=0; i < COVER_PAGESIZE; ++i)
	{
		delete coverList[i];
		delete cardImg[i];
		delete cardOverImg[i];
		delete coverImg[i];
		delete coverTxt[i];
	}

	delete card;
	delete cardOver;
	for(int s = SHAPE_SQUARE; s <= SHAPE_WIDE; s++)
	{
		delete cardShape[s];
		delete cardShapeOver[s];
	}
	delete placeholder;
	delete folder;

	delete btnSoundOver;
	delete btnSoundClick;
	delete trigHeldA;
	delete trigA;
	delete trig2;
}

void GuiCoverBrowser::SetFocus(int f)
{
	focus = f;

	for(int i=0; i < COVER_PAGESIZE; i++)
		coverList[i]->ResetState();

	if(f == 1)
		coverList[selectedItem]->SetState(STATE_SELECTED);
}

void GuiCoverBrowser::ResetState()
{
	state = STATE_DEFAULT;
	stateChan = -1;
	selectedItem = 0;

	for(int i=0; i < COVER_PAGESIZE; i++)
		coverList[i]->ResetState();
}

void GuiCoverBrowser::TriggerUpdate()
{
	int newIndex = browser.selIndex - browser.pageIndex;

	if(newIndex >= COVER_PAGESIZE)
		newIndex = COVER_PAGESIZE - 1;
	else if(newIndex < 0)
		newIndex = 0;

	selectedItem = newIndex;
	listChanged = true;

	// The list may now hold other entries at the same indexes (a folder
	// change): every card shows its placeholder and name again until the
	// menu provides its cover.
	for(int i=0; i < COVER_PAGESIZE; i++)
		coverIndex[i] = -1;
}

int GuiCoverBrowser::NeedsCover(int i)
{
	if(i < 0 || i >= COVER_PAGESIZE)
		return -1;
	int idx = browser.pageIndex + i;
	if(idx >= browser.numEntries || !coverList[i]->IsVisible())
		return -1;
	return coverIndex[i] == idx ? -1 : idx;
}

void GuiCoverBrowser::SetCover(int i, int idx, u8 * img, int w, int h)
{
	if(i < 0 || i >= COVER_PAGESIZE || idx < 0 || idx >= browser.numEntries)
		return;

	if(img)
	{
		// the card takes the shape of the image: tall, square or wide
		static const float fit[3][2] = { { COVER_MAXW, COVER_MAXH }, { 156, 156 }, { 156, 112 } };
		int shape = ImageShape(w, h);
		cardImg[i]->SetImage(cardShape[shape]);
		cardOverImg[i]->SetImage(cardShapeOver[shape]);
		coverImg[i]->SetImage(img, w, h);
		float scale = fit[shape][0] / w;
		if(fit[shape][1] / h < scale)
			scale = fit[shape][1] / h;
		coverImg[i]->SetScale(scale);
		coverTxt[i]->SetText(NULL);
	}
	else
	{
		bool isFolder = browserList[idx].isdir || browserList[idx].icon != ICON_NONE;
		cardImg[i]->SetImage(card);
		cardOverImg[i]->SetImage(cardOver);
		coverImg[i]->SetImage(isFolder ? folder : placeholder);
		coverImg[i]->SetScale(1);
		coverTxt[i]->SetText(browserList[idx].displayname);
	}
	coverIndex[i] = idx;
}

void GuiCoverBrowser::Draw()
{
	if(!this->IsVisible())
		return;

	for(int i=0; i < COVER_PAGESIZE; ++i)
		if(i != selectedItem)
			coverList[i]->Draw();
	coverList[selectedItem]->Draw(); // the grown card on top of its neighbours

	if(browser.pageIndex > 0)
		arrowLeftBtn->Draw();
	if(browser.pageIndex + COVER_PAGESIZE < browser.numEntries)
		arrowRightBtn->Draw();

	this->UpdateEffects();
}

// The row scrolled by d entries: the cards that stay on screen slide to their
// new place with their cover, name and shape, so only the cards entering the
// row start from the placeholder (instead of all of them).
void GuiCoverBrowser::RotateSlots(int d)
{
	const int N = COVER_PAGESIZE;
	GuiButton * bl[N];
	GuiImage * ci[N], * co[N], * cv[N];
	GuiText * ct[N];
	int idx[N];

	for(int i=0; i < N; i++)
	{
		int src = ((i + d) % N + N) % N;
		bl[i] = coverList[src];
		ci[i] = cardImg[src];
		co[i] = cardOverImg[src];
		cv[i] = coverImg[src];
		ct[i] = coverTxt[src];
		idx[i] = coverIndex[src];
	}

	int rowWidth = N * CARD_W + (N - 1) * CARD_GAP;
	int x0 = (width - rowWidth) / 2;

	for(int i=0; i < N; i++)
	{
		coverList[i] = bl[i];
		cardImg[i] = ci[i];
		cardOverImg[i] = co[i];
		coverImg[i] = cv[i];
		coverTxt[i] = ct[i];
		coverIndex[i] = idx[i];
		coverList[i]->SetPosition(x0 + i * (CARD_W + CARD_GAP), 0);
	}

	// the cards that came round to the other end are the entering ones
	for(int k = 0; k < (d < 0 ? -d : d); k++)
		coverIndex[d > 0 ? N - 1 - k : k] = -1;
}

// Move the selection by delta entries, scrolling the row when needed.
void GuiCoverBrowser::Shift(int delta)
{
	int sel = browser.pageIndex + selectedItem + delta;
	if(sel < 0)
		sel = 0;
	if(sel >= browser.numEntries)
		sel = browser.numEntries - 1;
	if(sel < 0)
		return;

	int page = browser.pageIndex;
	if(sel < page)
		page = sel;
	else if(sel >= page + COVER_PAGESIZE)
		page = sel - COVER_PAGESIZE + 1;

	if(page != browser.pageIndex)
	{
		int d = page - browser.pageIndex;
		browser.pageIndex = page;
		listChanged = true;
		if(d > -COVER_PAGESIZE && d < COVER_PAGESIZE)
			RotateSlots(d);
	}

	if(sel - page != selectedItem)
	{
		coverList[selectedItem]->ResetState();
		selectedItem = sel - page;
		coverList[selectedItem]->SetState(STATE_SELECTED);
	}
}

void GuiCoverBrowser::Update(GuiTrigger * t)
{
	if(state == STATE_DISABLED || !t)
		return;

	arrowLeftBtn->Update(t);
	arrowRightBtn->Update(t);

	if(arrowLeftBtn->GetState() == STATE_CLICKED)
	{
		arrowLeftBtn->ResetState();
		Shift(-COVER_PAGESIZE);
	}
	else if(arrowRightBtn->GetState() == STATE_CLICKED)
	{
		arrowRightBtn->ResetState();
		Shift(COVER_PAGESIZE);
	}

	if(focus)
	{
		if(t->Right())
			Shift(1);
		else if(t->Left())
			Shift(-1);
	}

	for(int i=0; i < COVER_PAGESIZE; ++i)
	{
		if(listChanged || numEntries != browser.numEntries)
		{
			if(browser.pageIndex + i < browser.numEntries)
			{
				if(coverList[i]->GetState() == STATE_DISABLED)
					coverList[i]->SetState(STATE_DEFAULT);
				coverList[i]->SetVisible(true);
				if(coverIndex[i] != browser.pageIndex + i)
				{
					// until the menu provides the cover: placeholder and name
					bool isFolder = browserList[browser.pageIndex + i].isdir ||
						browserList[browser.pageIndex + i].icon != ICON_NONE;
					cardImg[i]->SetImage(card);
					cardOverImg[i]->SetImage(cardOver);
					coverImg[i]->SetImage(isFolder ? folder : placeholder);
					coverImg[i]->SetScale(1);
					coverTxt[i]->SetText(browserList[browser.pageIndex + i].displayname);
					coverIndex[i] = -1;
				}
			}
			else
			{
				coverList[i]->SetVisible(false);
				coverList[i]->SetState(STATE_DISABLED);
				coverIndex[i] = -1;
			}
		}

		if(i != selectedItem && coverList[i]->GetState() == STATE_SELECTED)
			coverList[i]->ResetState();
		else if(focus && i == selectedItem && coverList[i]->GetState() == STATE_DEFAULT)
			coverList[selectedItem]->SetState(STATE_SELECTED, t->chan);

		int currChan = t->chan;
		if(t->wpad->ir.valid && !coverList[i]->IsInside(t->wpad->ir.x, t->wpad->ir.y))
			t->chan = -1;
		coverList[i]->Update(t);
		t->chan = currChan;

		if(coverList[i]->GetState() == STATE_SELECTED)
		{
			selectedItem = i;
			browser.selIndex = browser.pageIndex + i;
		}
	}

	listChanged = false;
	numEntries = browser.numEntries;

	if(updateCB)
		updateCB(this);
}
