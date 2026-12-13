// CEGUI uses insecure function in a template class -_-
#pragma warning(push)
#pragma warning(disable : 4996)       // _CRT_INSECURE_DEPRECATE, VS8: old string routines are deprecated

#include "WatcherWindow.h"

#include <Events/EventServer.h>
#include <Data/DataVisit.h>
#include <Data/StringUtils.h>
#include <Core/CoreServer.h>

#include <CEGUI/widgets/Editbox.h>
#include <CEGUI/widgets/MultiColumnList.h>
#include <CEGUI/widgets/ListboxTextItem.h>
#include <CEGUI/widgets/RadioButton.h>
#include <CEGUI/widgets/PushButton.h>

#define COL_NAME	0
#define COL_TYPE	1
#define COL_VALUE	2

namespace Debug
{

CWatcherWindow::CWatcherWindow()
{
	Init();
}
//---------------------------------------------------------------------

CWatcherWindow::~CWatcherWindow()
{
	for (UPTR i = 0; i < Watched.size(); ++i)
		Watched[i].Clear();

	UNSUBSCRIBE_EVENT(OnUIUpdate);
}
//---------------------------------------------------------------------

void CWatcherWindow::Init()
{
	pWnd->setDrawModeMask(UI::DrawModeFlagWindowOpaque);
	UPTR CEGUIChildCount = pWnd->getChildCount();
	for (UPTR i = 0; i < CEGUIChildCount; ++i)
		pWnd->getChildAtIndex(i)->setDrawModeMask(UI::DrawModeFlagWindowOpaque);

	pPatternEdit = (CEGUI::Editbox*)pWnd->getChild("PatternEdit");

	pList = (CEGUI::MultiColumnList*)pWnd->getChild("List");
	pList->addColumn("Name", COL_NAME, CEGUI::UDim(0, 300));
	pList->addColumn("Type", COL_TYPE, CEGUI::UDim(0, 100));
	pList->addColumn("Value", COL_VALUE, CEGUI::UDim(0, 200));
	pList->setSelectionMode(CEGUI::MultiColumnList::SelectionMode::RowSingle);
	pList->subscribeEvent(CEGUI::MultiColumnList::EventKeyDown,
		CEGUI::Event::Subscriber(&CWatcherWindow::OnKeyDown, this));

	CEGUI::RadioButton* pRBNEnv = (CEGUI::RadioButton*)pWnd->getChild("RBNEnv");
	pRBNEnv->setGroupID(0);

	CEGUI::RadioButton* pRBLua = (CEGUI::RadioButton*)pWnd->getChild("RBLua");
	pRBLua->setGroupID(0);

	pRBNEnv->setSelected(true);

	pNewWatchEdit = (CEGUI::Editbox*)pWnd->getChild("NewWatchEdit");
	pNewWatchEdit->subscribeEvent(CEGUI::Editbox::EventTextAccepted,
		CEGUI::Event::Subscriber(&CWatcherWindow::OnNewWatchedAccept, this));

	pWnd->getChild("BtnClear")->subscribeEvent(CEGUI::PushButton::EventClicked,
		CEGUI::Event::Subscriber(&CWatcherWindow::OnClearClick, this));

	pWnd->getChild("BtnAllVars")->subscribeEvent(CEGUI::PushButton::EventClicked,
		CEGUI::Event::Subscriber(&CWatcherWindow::OnAddVarsClick, this));

	if (IsVisible()) SUBSCRIBE_PEVENT(OnUIUpdate, CWatcherWindow, OnUIUpdate);
}
//---------------------------------------------------------------------

void CWatcherWindow::SetVisible(bool Visible)
{
	if (Visible) SUBSCRIBE_PEVENT(OnUIUpdate, CWatcherWindow, OnUIUpdate);
	else UNSUBSCRIBE_EVENT(OnUIUpdate);
	CUIWindow::SetVisible(Visible);
}
//---------------------------------------------------------------------

void CWatcherWindow::AddWatched(EVarType Type, const char* Name)
{
	CWatched& Curr = Watched.emplace_back();
	Curr.Type = Type;
	Curr.VarName = Name;

	if (!Curr.pNameItem)
	{
		Curr.pNameItem = n_new(CEGUI::ListboxTextItem(Name, 0, 0, false, false));
		Curr.pNameItem->setSelectionBrushImage("TaharezLook/MultiListSelectionBrush");
		Curr.pNameItem->setSelectionColours(CEGUI::Colour(0xff606099));
		Curr.pNameItem->setTextParsingEnabled(false);
	}
	else Curr.pNameItem->setText(Name);

	if (!Curr.pTypeItem)
	{
		Curr.pTypeItem = n_new(CEGUI::ListboxTextItem("", 0, 0, false, false));
		Curr.pTypeItem->setSelectionBrushImage("TaharezLook/MultiListSelectionBrush");
		Curr.pTypeItem->setSelectionColours(CEGUI::Colour(0xff606099));
		Curr.pTypeItem->setTextParsingEnabled(false);
	}

	if (!Curr.pValueItem)
	{
		Curr.pValueItem = n_new(CEGUI::ListboxTextItem("", 0, 0, false, false));
		Curr.pValueItem->setSelectionBrushImage("TaharezLook/MultiListSelectionBrush");
		Curr.pValueItem->setSelectionColours(CEGUI::Colour(0xff606099));
		Curr.pValueItem->setTextParsingEnabled(false);
	}
}
//---------------------------------------------------------------------

void CWatcherWindow::AddAllGlobals()
{
	UPTR i = Watched.size();
	for (auto& [Name, Value] : CoreSrv->Globals)
		AddWatched(DEM, Name.c_str());

	for (UPTR j = i; j < Watched.size(); ++j)
		Watched[j].Clear();
	Watched.resize(i);
}
//---------------------------------------------------------------------

bool CWatcherWindow::OnNewWatchedAccept(const CEGUI::EventArgs& e)
{
	std::string Name = CEGUI::String::convertUtf32ToUtf8(pNewWatchEdit->getText().c_str());
	if (Name.empty()) OK;

	CEGUI::RadioButton* pRBNEnv = (CEGUI::RadioButton*)pWnd->getChild("RBNEnv");
	AddWatched(pRBNEnv->isSelected() ? DEM : Lua, Name.c_str());

	OK;
}
//---------------------------------------------------------------------

bool CWatcherWindow::OnKeyDown(const CEGUI::EventArgs& e)
{
	const auto& ke = static_cast<const CEGUI::KeyEventArgs&>(e);

	if (ke.d_key == CEGUI::Key::Scan::DeleteKey)
	{
		CEGUI::ListboxItem* pSel = pList->getFirstSelectedItem();
		if (pSel)
		{
			unsigned int RowIdx = pList->getRowWithID((int)pSel);
			pList->removeRow(RowIdx);
			
			if (pList->getRowCount())
			{
				if (RowIdx >= pList->getRowCount()) --RowIdx;
				pList->setItemSelectState(CEGUI::MCLGridRef(RowIdx, COL_NAME), true);
			}
			
			for (auto It = Watched.begin(); It != Watched.end(); ++It)
				if (pSel == It->pNameItem)
				{
					It->Clear();
					Watched.erase(It);
					break;
				}
			
			OK;
		}
	}

	FAIL;
}
//---------------------------------------------------------------------

bool CWatcherWindow::OnClearClick(const CEGUI::EventArgs& e)
{
	pList->resetList();
	for (UPTR i = 0; i < Watched.size(); ++i)
		Watched[i].Clear();
	Watched.clear();
	OK;
}
//---------------------------------------------------------------------

bool CWatcherWindow::OnAddVarsClick(const CEGUI::EventArgs& e)
{
	AddAllGlobals();
	OK;
}
//---------------------------------------------------------------------

static std::pair<std::string, std::string> DescribeValue(std::string_view Source, const Data::CData& Value)
{
	return Data::Visit(Value, [Source](const auto& TypedValue) -> std::pair<std::string, std::string>
	{
		using T = std::remove_cvref_t<decltype(TypedValue)>;
		std::string Type(Source);
		Type += ' ';
		if constexpr (std::is_same_v<T, Data::CVoid>)
		{
			Type += "<unknown>";
			return { std::move(Type), "<unknown>" };
		}
		else
		{
			Type += Data::TEntryAt<Data::TValueTypes, Data::ValueTypeIndex<T>>::Name;
			if constexpr (Data::HasStringForm<T>) return { std::move(Type), StringUtils::ToString(TypedValue) };
			else if constexpr (std::is_same_v<T, Data::PDataArray>) return { std::move(Type), "[...]" };
			else if constexpr (std::is_same_v<T, Data::PParams>) return { std::move(Type), "{...}" };
			else return { std::move(Type), "<binary>" };
		}
	});
}
//---------------------------------------------------------------------

bool CWatcherWindow::OnUIUpdate(Events::CEventDispatcher* pDispatcher, const Events::CEventBase& Event)
{
	std::string Pattern = CEGUI::String::convertUtf32ToUtf8(pPatternEdit->getText().c_str());
	const bool CheckMatch = !Pattern.empty() && Pattern != "*";

	int i = 0;
	for (auto It = Watched.begin(); It != Watched.end(); It++, ++i)
	{
		if (!CheckMatch || StringUtils::MatchesPattern(It->VarName.c_str(), Pattern.c_str()))
		{
			if (It->Type == DEM)
			{
				Data::CData CurrVar;

				if (CoreSrv->GetGlobal(It->VarName.c_str(), CurrVar))
				{
					const auto [Type, Text] = DescribeValue("DEM", CurrVar);
					It->pTypeItem->setText(Type.c_str());
					It->pValueItem->setText(Text.c_str());
				}
				else
				{
					It->pTypeItem->setText("DEM");
					It->pValueItem->setText("<not found in /sys/var>");
				}
			}
			else if (It->Type == Lua)
			{
				char Script[256];	
				_snprintf(Script, sizeof(Script) - 1, "return %s", It->VarName.c_str());
				Data::CData Output;
				//ScriptSrv->RunScript(Script, -1, &Output);

				//!!!Data.ToString!
				if (Output.IsVoid())
				{
					It->pTypeItem->setText("Lua <unknown>");
					It->pValueItem->setText("nil, not found or unsupported lua type (function, userdata)");
				}
				else
				{
					const auto [Type, Text] = DescribeValue("Lua", Output);
					It->pTypeItem->setText(Type.c_str());
					It->pValueItem->setText(Text.c_str());
				}
			}

			if (It->RowID == -1)
			{
				It->RowID = (int)It->pNameItem; //???!!!
				int RowIdx = pList->addRow(It->RowID);
				pList->setItem(It->pNameItem, COL_NAME, RowIdx);
				pList->setItem(It->pTypeItem, COL_TYPE, RowIdx);
				pList->setItem(It->pValueItem, COL_VALUE, RowIdx);
			}
		}
		else
		{
			if (It->RowID != -1) pList->removeRow(pList->getRowWithID(It->RowID));
			It->RowID = -1;
		}
	}

	//???!!!how to redraw changed items another way?
	pList->invalidate();

	//if (!MatchCount) textView->AppendLine("no matches");

	OK;
}
//---------------------------------------------------------------------

void CWatcherWindow::CWatched::Clear()
{
	n_delete(pNameItem);
	pNameItem = nullptr;
	n_delete(pTypeItem);
	pTypeItem = nullptr;
	n_delete(pValueItem);
	pValueItem = nullptr;
}
//---------------------------------------------------------------------

}

#pragma warning(pop)
