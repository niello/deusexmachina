#include "Application.h"

#include <Core/ApplicationState.h>
#include <IO/IOServer.h>
#include <IO/FSBrowser.h>
#include <IO/PathUtils.h>
#include <Events/EventServer.h>
#include <Resources/ResourceManager.h>
#include <Resources/Resource.h>
#include <Math/Math.h>
#include <System/Platform.h>
#include <System/SystemEvents.h>
#include <System/OSWindow.h>
#include <System/OSFileSystem.h>
#include <Frame/View.h>
#include <Render/SwapChain.h>
#include <Render/GPUDriver.h>
#include <Render/VideoDriverFactory.h>
#include <Data/ParamsUtils.h>
#include <Data/StringUtils.h>
#include <Input/InputTranslator.h>
#include <regex>

// Scene bootstrapper includes
// TODO: consider incapsulating into methods of relevant subsystems
#include <Frame/GraphicsResourceManager.h>
#include <Frame/RenderPhaseGeometry.h>
#include <UI/RenderPhaseGUI.h>
#include <Debug/RenderPhaseDebugDraw.h>
//
#include <Render/Model.h>
#include <Render/Material.h>
#include <Render/Effect.h>
#include <Render/Mesh.h>
#include <Render/ModelRenderer.h>
#include <Render/Skybox.h>
#include <Render/SkyboxRenderer.h>
#include <Render/Terrain.h>
#include <Render/TerrainRenderer.h>
//
#include <Frame/RenderPath.h>
#include <Frame/Renderables/ModelAttribute.h>
#include <Frame/Renderables/TerrainAttribute.h>
#include <Frame/Renderables/SkyboxAttribute.h>
#include <Frame/Lights/DirectionalLightAttribute.h>
#include <Frame/Lights/PointLightAttribute.h>
#include <Frame/Lights/SpotLightAttribute.h>
#include <Frame/Lights/IBLAmbientLightAttribute.h>
#include <Frame/SkinAttribute.h>
#include <Frame/SkinProcessorAttribute.h>
#include <Frame/CameraAttribute.h>
#include <Scene/LODGroup.h>
#include <Core/Factory.h>
#include <Render/SkinInfo.h>
#include <Render/SkinInfoLoaderSKN.h>
#include <Render/MeshData.h>
#include <Render/MeshLoaderNVX2.h>
#include <Render/MeshLoaderMSH.h>
#include <Render/TextureData.h>
#include <Render/TextureLoaderTGA.h>
#include <Render/TextureLoaderDDS.h>
#include <Render/TextureLoaderCDLOD.h>
#include <Render/CDLODData.h>
#include <Render/CDLODDataLoader.h>
#include <Physics/CollisionLoaderCDLOD.h>
#include <Physics/CollisionLoaderHRD.h>
#include <Physics/CollisionAttribute.h>
#include <Physics/PhysicsLevel.h>
#include <Physics/PhysicsObject.h>
#include <Animation/AnimationClip.h>
#include <Animation/AnimationLoaderANM.h>
#include <Physics/CollisionShape.h>
#include <Scene/SceneNode.h>
#include <Scene/SceneNodeLoaderSCN.h>
#include <Scripting/ScriptAsset.h>
#include <Scripting/ScriptAssetLoader.h>
#include <Scripting/ScriptFragmentCache.h>
#include <Scripting/SolLow.h>

namespace DEM::Core
{

static std::string GetProfilesPath(const std::string& AppDataPath)
{
	return AppDataPath + "profiles/";
}
//---------------------------------------------------------------------

static std::string GetUserProfilePath(const std::string& AppDataPath, const char* pUserID)
{
	std::string Path = GetProfilesPath(AppDataPath);
	Path += pUserID;
	PathUtils::EnsurePathHasEndingDirSeparator(Path);
	return Path;
}
//---------------------------------------------------------------------

static std::string GetUserSavesPath(const std::string& AppDataPath, const char* pUserID)
{
	return GetUserProfilePath(AppDataPath, pUserID) + "saves/";
}
//---------------------------------------------------------------------

static std::string GetUserScreenshotsPath(const std::string& AppDataPath, const char* pUserID)
{
	return GetUserProfilePath(AppDataPath, pUserID) + "screenshots/";
}
//---------------------------------------------------------------------

static std::string GetUserCurrDataPath(const std::string& AppDataPath, const char* pUserID)
{
	return GetUserProfilePath(AppDataPath, pUserID) + "current/";
}
//---------------------------------------------------------------------

static std::string GetUserSettingsFilePath(const std::string& AppDataPath, const char* pUserID)
{
	return GetUserProfilePath(AppDataPath, pUserID) + "Settings.hrd";
}
//---------------------------------------------------------------------

//???empty constructor, add Init to process init-time failures?
CApplication::CApplication(Sys::IPlatform& _Platform)
	: Platform(_Platform)
#ifdef TRACY_ENABLE
		// Leave one core for tracy worker and one for Tracy.exe
	, _JobSystem({ DEM::Jobs::CWorkerConfig::Normal(static_cast<uint8_t>(std::clamp<size_t>(std::thread::hardware_concurrency(), 2, DEM::Jobs::MAX_WORKERS - 4) - 2)), DEM::Jobs::CWorkerConfig::Sleepy(4) })
#else
	, _JobSystem({ DEM::Jobs::CWorkerConfig::Default(4), DEM::Jobs::CWorkerConfig::Sleepy(4) })
#endif
{
	// create default file system from platform
	// setup hard assigns from platform and application

	n_new(::Events::CEventServer);

	::Sys::DbgOut(LUA_RELEASE); ::Sys::DbgOut("\n");
	_ScriptState = std::make_unique<sol::state>();
	_ScriptState->open_libraries(sol::lib::base);
	Scripting::RegisterBasicTypes(*_ScriptState);
	_ScriptFragments = std::make_unique<Scripting::CScriptFragmentCache>(*_ScriptState);

	IOServer.reset(n_new(IO::CIOServer));
	ResMgr.reset(n_new(Resources::CResourceManager(IOServer.get())));

	// Initialize unclaimed input translator. It is used to translate input from
	// devices not yet tied to a specific user. Typically only UI receives that input.
	UnclaimedInput = std::move(CreateInput(CStrID::Empty));

	// Attach all existing input devices to the unclaimed context
	std::vector<Input::PInputDevice> InputDevices;
	Platform.EnumInputDevices(InputDevices);
	for (auto& Device : InputDevices)
		UnclaimedInput->ConnectToDevice(Device.Get());

	DISP_SUBSCRIBE_NEVENT(&_Platform, InputDeviceArrived, CApplication, OnInputDeviceArrived);
	DISP_SUBSCRIBE_NEVENT(&_Platform, InputDeviceRemoved, CApplication, OnInputDeviceRemoved);
}
//---------------------------------------------------------------------

CApplication::~CApplication()
{
	Term();
	if (::Events::CEventServer::HasInstance()) n_delete(EventSrv);
}
//---------------------------------------------------------------------

IO::CIOServer& CApplication::IO() const
{
	return *IOServer;
}
//---------------------------------------------------------------------

Resources::CResourceManager& CApplication::ResourceManager() const
{
	return *ResMgr;
}
//---------------------------------------------------------------------

bool CApplication::IsValidUserProfileName(const char* pUserID, UPTR MaxLength) const
{
	if (!pUserID || !*pUserID || !MaxLength) FAIL;

	std::string UserStr(pUserID);

	std::smatch smatch;
	std::regex regex("^[\\w .\\-+()]{1," + std::to_string(MaxLength) + "}$");
	if (!std::regex_match(UserStr, smatch, regex) || smatch.empty()) FAIL;

	// TODO: checking WritablePath FS is more correct, it can be implemented
	// to support file names not supported by a native FS.
	if (!Platform.GetFileSystemInterface()->IsValidFileName(pUserID)) FAIL;

	if (UserProfileExists(pUserID)) FAIL;

	OK;
}
//---------------------------------------------------------------------

bool CApplication::UserProfileExists(const char* pUserID) const
{
	//???must be case-insensitive regardless of FS?
	const std::string Path = GetUserProfilePath(WritablePath, pUserID);
	return IO().DirectoryExists(Path.c_str());
}
//---------------------------------------------------------------------

CStrID CApplication::CreateUserProfile(const char* pUserID, bool Overwrite)
{
	if (!IsValidUserProfileName(pUserID)) return CStrID::Empty;

	std::string UserID(StringUtils::Trim(pUserID));

	if (UserProfileExists(pUserID))
	{
		if (!Overwrite || !DeleteUserProfile(pUserID)) return CStrID::Empty;
	}

	const std::string Path = GetUserProfilePath(WritablePath, pUserID);
	if (!IO().CreateDirectory(Path.c_str())) return CStrID::Empty;

	bool Result = true;

	if (Result && !IO().CopyFile(UserSettingsTemplate.c_str(), (Path + "Settings.hrd").c_str())) Result = false;
	if (Result && !IO().CreateDirectory((Path + "saves").c_str())) Result = false;
	if (Result && !IO().CreateDirectory((Path + "screenshots").c_str())) Result = false;
	if (Result && !IO().CreateDirectory((Path + "current").c_str())) Result = false;

	if (!Result)
	{
		IO().DeleteDirectory(Path.c_str());
		return CStrID::Empty;
	}

	return CStrID(UserID);
}
//---------------------------------------------------------------------

bool CApplication::DeleteUserProfile(const char* pUserID)
{
	// Can't delete current user
	if (CurrentUserID == pUserID) FAIL;

	//???or deactivate?
	if (IsUserActive(CStrID(pUserID))) FAIL;

	return IO().DeleteDirectory(GetUserProfilePath(WritablePath, pUserID).c_str());
}
//---------------------------------------------------------------------

UPTR CApplication::EnumUserProfiles(std::vector<CStrID>& Out) const
{
	std::string ProfilesDir = GetProfilesPath(WritablePath);
	if (!IO().DirectoryExists(ProfilesDir.c_str())) return 0;

	const UPTR OldCount = Out.size();

	IO::CFSBrowser Browser;
	Browser.SetAbsolutePath(ProfilesDir.c_str());
	if (!Browser.IsCurrDirEmpty()) do
	{
		if (Browser.IsCurrEntryDir())
			Out.push_back(CStrID(Browser.GetCurrEntryName()));
	}
	while (Browser.NextCurrDirEntry());

	return Out.size() - OldCount;
}
//---------------------------------------------------------------------

CStrID CApplication::ActivateUser(CStrID UserID, Input::PInputTranslator&& Input)
{
	if (!UserID.IsValid()) return CStrID::Empty;

	if (std::ranges::find(ActiveUsers, UserID, &CUser::ID) != ActiveUsers.cend()) return UserID;

	std::string Path = GetUserProfilePath(WritablePath, UserID.CStr());
	PathUtils::EnsurePathHasEndingDirSeparator(Path);

	if (!IO().DirectoryExists(Path.c_str())) return CStrID::Empty;

	{
		CUser NewUser;
		NewUser.ID = UserID;

		// OnSettingsLoaded is not sent here, subscribe on OnUserActivated
		NewUser.Settings = ParamsUtils::LoadParamsFromHRD(GetUserSettingsFilePath(WritablePath, UserID.CStr()).c_str());
		if (!NewUser.Settings) return CStrID::Empty;

		ActiveUsers.push_back(std::move(NewUser));
	}

	// Load input params after activating the user
	if (Input)
	{
		ActiveUsers.back().Input = std::move(Input);
		ActiveUsers.back().Input->SetUserID(UserID);
	}
	else
	{
		ActiveUsers.back().Input = std::move(CreateInput(UserID));
	}

	Data::PParams Params = n_new(Data::CParams(1));
	Params->Set(CStrID("UserID"), UserID);
	EventSrv->FireEvent(CStrID("OnUserActivated"), Params);

	//???need current user at all? maybe end-application must handle it?
	// Make an activated user current if there was no current user
	if (!CurrentUserID.IsValid())
	{
		// All unclaimed input is assigned to the first user
		UnclaimedInput->TransferAllDevices(ActiveUsers.back().Input.get());

		CurrentUserID = UserID;

		Data::PParams Params = n_new(Data::CParams(2));
		Params->Set(CStrID("Old"), CStrID::Empty);
		Params->Set(CStrID("New"), CurrentUserID);
		EventSrv->FireEvent(CStrID("OnCurrentUserChanged"), Params);
	}

	return UserID;
}
//---------------------------------------------------------------------

void CApplication::DeactivateUser(CStrID UserID)
{
	auto It = std::ranges::find(ActiveUsers, UserID, &CUser::ID);
	if (It == ActiveUsers.end()) return;

	if (It->SettingsChanged && It->Settings)
		ParamsUtils::SaveParamsToHRD(GetUserSettingsFilePath(WritablePath, UserID.CStr()).c_str(), *It->Settings);

	// All user input is returned to unclaimed
	It->Input->TransferAllDevices(UnclaimedInput.get());

	if (CurrentUserID == UserID)
	{
		auto NewUserIt = std::find_if(ActiveUsers.begin(), ActiveUsers.end(), [UserID](const CUser& User) { return User.ID != UserID; });

		CurrentUserID = (NewUserIt == ActiveUsers.end()) ? CStrID::Empty : NewUserIt->ID;

		Data::PParams Params = n_new(Data::CParams(2));
		Params->Set(CStrID("Old"), UserID);
		Params->Set(CStrID("New"), CurrentUserID);
		EventSrv->FireEvent(CStrID("OnCurrentUserChanged"), Params);
	}

	ActiveUsers.erase(It);

	Data::PParams Params = n_new(Data::CParams(1));
	Params->Set(CStrID("UserID"), UserID);
	EventSrv->FireEvent(CStrID("OnUserDeactivated"), Params);
}
//---------------------------------------------------------------------

bool CApplication::IsUserActive(CStrID UserID) const
{
	auto It = std::ranges::find(ActiveUsers, UserID, &CUser::ID);
	return It != ActiveUsers.cend();
}
//---------------------------------------------------------------------

Input::CInputTranslator* CApplication::GetUserInput(CStrID UserID) const
{
	auto It = std::ranges::find(ActiveUsers, UserID, &CUser::ID);
	return It == ActiveUsers.cend() ? nullptr : It->Input.get();
}
//---------------------------------------------------------------------

Input::CInputTranslator* CApplication::GetUnclaimedInput() const
{
	return UnclaimedInput.get();
}
//---------------------------------------------------------------------

Input::PInputTranslator CApplication::CreateInput(CStrID UserID) const
{
	Input::PInputTranslator NewInput(n_new(Input::CInputTranslator(UserID)));

	// Initialize a bypass context for UI
	const CStrID sidUIBypass("UIBypass");
	NewInput->CreateContext(sidUIBypass, true);
	NewInput->EnableContext(sidUIBypass);

	if (InputDesc)
	{
		NewInput->LoadSettings(*InputDesc);
		NewInput->UpdateParams(*this);
	}

	return NewInput;
}
//---------------------------------------------------------------------

void CApplication::ParseCommandLine(const char* pCmdLine)
{
	if (!pCmdLine || !*pCmdLine) return;

	// TODO: implement through CLI11
	NOT_IMPLEMENTED;

	//!!!DBG TMP!
	if (!strcmp(pCmdLine, "-O TestFloat=999.0"))
	{
		OverrideSettings = n_new(Data::CParams(1));
		OverrideSettings->Set(CStrID("TestFloat"), 999.f);

		Data::PParams Params = n_new(Data::CParams(2));
		Params->Set(CStrID("UserID"), CStrID::Empty);
		Params->Set(CStrID("Key"), CStrID("TestFloat"));
		EventSrv->FireEvent(CStrID("OnSettingChanged"), Params);
	}
}
//---------------------------------------------------------------------

bool CApplication::LoadGlobalSettings(const char* pFilePath)
{
	ZoneScoped;

	GlobalSettingsPath = pFilePath;

	Data::PParams NewSettings = ParamsUtils::LoadParamsFromHRD(pFilePath);
	if (!NewSettings) FAIL;

	GlobalSettings = NewSettings;
	GlobalSettingsChanged = false;

	Data::PParams Params = n_new(Data::CParams(1));
	Params->Set(CStrID("UserID"), CStrID::Empty);
	EventSrv->FireEvent(CStrID("OnSettingsLoaded"), Params);

	OK;
}
//---------------------------------------------------------------------

void CApplication::SaveSettings()
{
	// Save global settings if necessary
	if (GlobalSettingsChanged && GlobalSettings)
	{
		if (GlobalSettingsPath.empty() ||
			IO().IsFileReadOnly(GlobalSettingsPath.c_str()) ||
			!ParamsUtils::SaveParamsToHRD(GlobalSettingsPath.c_str(), *GlobalSettings))
		{
			::Sys::Error("CApplication::SaveSettings() > failed to save global settings\n");
		}
		else
			GlobalSettingsChanged = false;
	}

	for (auto& User : ActiveUsers)
	{
		if (User.SettingsChanged && User.Settings)
		{
			const auto UserSettingsPath = GetUserSettingsFilePath(WritablePath, User.ID.CStr());

			if (UserSettingsPath.empty() ||
				IO().IsFileReadOnly(UserSettingsPath.c_str()) ||
				!ParamsUtils::SaveParamsToHRD(UserSettingsPath.c_str(), *User.Settings))
			{
				::Sys::Error("CApplication::SaveSettings() > failed to save user settings\n");
			}
			else
				User.SettingsChanged = false;
		}
	}
}
//---------------------------------------------------------------------

Data::CData* CApplication::FindSetting(const char* pKey, CStrID UserID) const
{
	CStrID Key(pKey);
	Data::CData* pData = nullptr;

	if (OverrideSettings && OverrideSettings->TryGet(pData, Key))
		return pData;

	if (UserID.IsValid())
	{
		auto It = std::ranges::find(ActiveUsers, UserID, &CUser::ID);
		if (It == ActiveUsers.cend())
		{
			::Sys::Error("CApplication::GetSetting() > requested user is inactive");
			return nullptr;
		}

		if (It->Settings && It->Settings->TryGet(pData, Key))
			return pData;
	}

	if (GlobalSettings && GlobalSettings->TryGet(pData, Key))
		return pData;

	return nullptr;
}
//---------------------------------------------------------------------

// For internal use only. Made private to avoid declaring this in a header.
template<class T>
T CApplication::GetSetting(const char* pKey, const T& Default, CStrID UserID) const
{
	const Data::CData* pData = FindSetting(pKey, UserID);
	return (pData && pData->IsA<T>()) ? pData->GetValue<T>() : Default;
}
//---------------------------------------------------------------------

bool CApplication::GetBoolSetting(const char* pKey, bool Default, CStrID UserID) const
{
	return GetSetting<bool>(pKey, Default, UserID);
}
//---------------------------------------------------------------------

int CApplication::GetIntSetting(const char* pKey, int Default, CStrID UserID) const
{
	return GetSetting<int>(pKey, Default, UserID);
}
//---------------------------------------------------------------------

float CApplication::GetFloatSetting(const char* pKey, float Default, CStrID UserID) const
{
	return GetSetting<float>(pKey, Default, UserID);
}
//---------------------------------------------------------------------

std::string CApplication::GetStringSetting(const char* pKey, const std::string& Default, CStrID UserID) const
{
	return GetSetting<std::string>(pKey, Default, UserID);
}
//---------------------------------------------------------------------

bool CApplication::SetSetting(const char* pKey, const Data::CData& Value, CStrID UserID)
{
	CStrID Key(pKey);
	Data::CParams* pSettings = nullptr;

	auto It = ActiveUsers.end();
	if (UserID.IsValid())
	{
		It = std::ranges::find(ActiveUsers, UserID, &CUser::ID);
		if (It == ActiveUsers.end())
		{
			::Sys::Error("CApplication::SetSetting() > requested user is inactive");
			FAIL;
		}

		if (!It->Settings) It->Settings = n_new(Data::CParams);
		pSettings = It->Settings.Get();
	}
	else
	{
		if (!GlobalSettings) GlobalSettings = n_new(Data::CParams);
		pSettings = GlobalSettings.Get();
	}

	Data::CParam* pPrm = pSettings->Find(Key);

	// Value not changed
	if (pPrm && pPrm->GetRawValue() == Value) FAIL;

	if (pPrm) pPrm->SetValue(Value);
	else pSettings->Set(Key, Value);

	if (UserID.IsValid())
		It->SettingsChanged = true;
	else
		GlobalSettingsChanged = true;

	Data::PParams Params = n_new(Data::CParams(2));
	Params->Set(CStrID("UserID"), UserID);
	Params->Set(CStrID("Key"), Key);
	EventSrv->FireEvent(CStrID("OnSettingChanged"), Params);

	OK;
}
//---------------------------------------------------------------------

bool CApplication::SetBoolSetting(const char* pKey, bool Value, CStrID UserID)
{
	return SetSetting(pKey, Value, UserID);
}
//---------------------------------------------------------------------

bool CApplication::SetIntSetting(const char* pKey, int Value, CStrID UserID)
{
	return SetSetting(pKey, Value, UserID);
}
//---------------------------------------------------------------------

bool CApplication::SetFloatSetting(const char* pKey, float Value, CStrID UserID)
{
	return SetSetting(pKey, Value, UserID);
}
//---------------------------------------------------------------------

bool CApplication::SetStringSetting(const char* pKey, const std::string& Value, CStrID UserID)
{
	return SetSetting(pKey, Value, UserID);
}
//---------------------------------------------------------------------

// Creates a GUI window most suitable for 3D scene rendering, based on app & profile settings
int CApplication::CreateRenderWindow(Render::CGPUDriver& GPU, const Data::CRect& Rect)
{
	ZoneScoped;

	auto Wnd = Platform.CreateGUIWindow();
	Wnd->SetRect(Rect);

	Render::CRenderTargetDesc BBDesc;
	BBDesc.Format = Render::PixelFmt_DefaultBackBuffer;
	BBDesc.MSAAQuality = Render::MSAA_None;
	BBDesc.UseAsShaderInput = false;
	BBDesc.MipLevels = 0;
	BBDesc.Width = 0;
	BBDesc.Height = 0;

	Render::CSwapChainDesc SCDesc;
	SCDesc.BackBufferCount = 2;
	SCDesc.SwapMode = Render::SwapMode_CopyDiscard;
	SCDesc.Flags = Render::SwapChain_VSync;

	const int SwapChainID = GPU.CreateSwapChain(BBDesc, SCDesc, Wnd);
	n_assert(GPU.SwapChainExists(SwapChainID));
	return SwapChainID;
}
//---------------------------------------------------------------------

// Initializes 3D graphics, resources etc and makes an application ready to work with 3D scenes.
// This function is intended for fast typical setup and may be completely replaced with an application
// code if more sophisticated initialization is required. Don't call more than once!
Frame::PGraphicsResourceManager CApplication::BootstrapGraphics(Render::PVideoDriverFactory Gfx)
{
	ZoneScoped;

	// Register render path and scene node attribute classes in the factory

	CFactory::Instance().Register<
		Frame::CRenderPhaseGUI, Frame::CRenderPhaseGeometry, Frame::CRenderPhaseDebugDraw,
		Render::CModel, Render::CModelRenderer, Render::CSkybox, Render::CSkyboxRenderer, Render::CTerrain, Render::CTerrainRenderer,
		Frame::CModelAttribute, Frame::CTerrainAttribute, Frame::CSkyboxAttribute, Frame::CSkinAttribute, Frame::CCameraAttribute,
		Frame::CDirectionalLightAttribute, Frame::CPointLightAttribute, Frame::CSpotLightAttribute, Frame::CIBLAmbientLightAttribute,
		Physics::CCollisionAttribute, Scene::CLODGroup>();

	// Initialize the default graphics device

	if (!Gfx->Create())
	{
		::Sys::Error("Can't create video driver factory");
		return nullptr;
	}

	Render::PGPUDriver GPU = Gfx->CreateGPUDriver(Render::Adapter_Primary, Render::GPU_Hardware);
	if (!GPU)
	{
		::Sys::Error("Can't create GPU driver");
		return nullptr;
	}

	// Register resource loaders

	ResMgr->RegisterDefaultCreator("scn", &DEM::Core::RTTIOf<Scene::CSceneNode>, n_new(Resources::CSceneNodeLoaderSCN(*ResMgr)));
	ResMgr->RegisterDefaultCreator("anm", &DEM::Core::RTTIOf<DEM::Anim::CAnimationClip>, n_new(Resources::CAnimationLoaderANM(*ResMgr)));
	ResMgr->RegisterDefaultCreator("cdlod", &DEM::Core::RTTIOf<Render::CCDLODData>, n_new(Resources::CCDLODDataLoader(*ResMgr)));
	ResMgr->RegisterDefaultCreator("cdlod", &DEM::Core::RTTIOf<Render::CTextureData>, n_new(Resources::CTextureLoaderCDLOD(*ResMgr)));
	ResMgr->RegisterDefaultCreator("cdlod", &DEM::Core::RTTIOf<Physics::CCollisionShape>, n_new(Resources::CCollisionLoaderCDLOD(*ResMgr)));
	ResMgr->RegisterDefaultCreator("hrd", &DEM::Core::RTTIOf<Physics::CCollisionShape>, n_new(Resources::CCollisionLoaderHRD(*ResMgr)));
	ResMgr->RegisterDefaultCreator("nvx2", &DEM::Core::RTTIOf<Render::CMeshData>, n_new(Resources::CMeshLoaderNVX2(*ResMgr)));
	ResMgr->RegisterDefaultCreator("msh", &DEM::Core::RTTIOf<Render::CMeshData>, n_new(Resources::CMeshLoaderMSH(*ResMgr)));
	ResMgr->RegisterDefaultCreator("skn", &DEM::Core::RTTIOf<Render::CSkinInfo>, n_new(Resources::CSkinInfoLoaderSKN(*ResMgr)));
	ResMgr->RegisterDefaultCreator("dds", &DEM::Core::RTTIOf<Render::CTextureData>, n_new(Resources::CTextureLoaderDDS(*ResMgr)));
	ResMgr->RegisterDefaultCreator("tga", &DEM::Core::RTTIOf<Render::CTextureData>, n_new(Resources::CTextureLoaderTGA(*ResMgr)));
	ResMgr->RegisterDefaultCreator("lua", &DEM::Core::RTTIOf<DEM::Scripting::CScriptAsset>, n_new(Resources::CScriptAssetLoader(*ResMgr, *_ScriptState)));

	// Return graphics resource manager object, which allows to create frame views

	return n_new(Frame::CGraphicsResourceManager(*ResMgr, *GPU, &_JobSystem));
}
//---------------------------------------------------------------------

bool CApplication::Run(PApplicationState InitialState)
{
	BaseTime = Platform.GetSystemTime();
	PrevTime = BaseTime;
	FrameTime = 0.0;
	FPSStartTime = BaseTime;
	FPSFrameCount = 0;
	FPS = 0.f;

	if (InitialState && (&InitialState->GetApplication()) != this)
	{
		::Sys::Error("CApplication::Run() > state is not attached to this application");
		FAIL;
	}

	_RequestedState = InitialState;

	return InitialState.IsValidPtr();
}
//---------------------------------------------------------------------

bool CApplication::Update()
{
	ZoneScoped;

	// Update time

	constexpr double MAX_FRAME_TIME = 0.25;

	const double CurrTime = Platform.GetSystemTime();
	FrameTime = CurrTime - PrevTime;
	if (FrameTime < 0.0) FrameTime = 1.0 / 60.0;
	else if (FrameTime > MAX_FRAME_TIME) FrameTime = MAX_FRAME_TIME;
	FrameTime *= TimeScale;

	PrevTime = CurrTime;

	++FPSFrameCount;
	if (CurrTime - FPSStartTime >= 1.0)
	{
		FPS = static_cast<float>(FPSFrameCount / (CurrTime - FPSStartTime));
		FPSStartTime = CurrTime;
		FPSFrameCount = 0;
	}

	// Dump setting changes

	SaveSettings();

	// Process OS messages etc

	if (!Platform.Update()) return false;

	// Update application state

	while (_CurrState != _RequestedState)
	{
		// Remember requested state for the case it is changed in OnExit or OnEnter
		// NB: don't abuse it, because it can lead to infinite loop here!
		PApplicationState RequestedStateCopy = _RequestedState;

		if (_CurrState) _CurrState->OnExit(RequestedStateCopy.Get());
		if (RequestedStateCopy) RequestedStateCopy->OnEnter(_CurrState.Get());
		_CurrState = RequestedStateCopy;
	}

	if (!_CurrState) return false;

	_RequestedState = _CurrState->Update(FrameTime);

	// Tracy main frame mark
	FrameMark;

	return true;
}
//---------------------------------------------------------------------

//!!!Init()'s pair!
void CApplication::Term()
{
	SaveSettings();

	UNSUBSCRIBE_EVENT(InputDeviceArrived);
	UNSUBSCRIBE_EVENT(InputDeviceRemoved);
	UNSUBSCRIBE_EVENT(OnClosing);

	//!!!kill all windows!
}
//---------------------------------------------------------------------

void CApplication::RequestState(PApplicationState NewState)
{
	n_assert(!NewState || &NewState->GetApplication() == this);
	_RequestedState = NewState;
}
//---------------------------------------------------------------------

CApplicationState* CApplication::GetCurrentState() const
{
	return _CurrState.Get();
}
//---------------------------------------------------------------------

void CApplication::ExitOnWindowClosed(Sys::COSWindow* pWindow)
{
	if (pWindow)
	{
		DISP_SUBSCRIBE_PEVENT(pWindow, OnClosing, CApplication, OnMainWindowClosing);
	}
	else
	{
		UNSUBSCRIBE_EVENT(OnClosing);
	}
}
//---------------------------------------------------------------------

bool CApplication::OnMainWindowClosing(::Events::CEventDispatcher* pDispatcher, const ::Events::CEventBase& Event)
{
	UNSUBSCRIBE_EVENT(OnClosing);
	RequestState(nullptr);
	OK;
}
//---------------------------------------------------------------------

bool CApplication::OnInputDeviceArrived(::Events::CEventDispatcher* pDispatcher, const ::Events::CEventBase& Event)
{
	const Event::InputDeviceArrived& Ev = static_cast<const Event::InputDeviceArrived&>(Event);

	// All new unclaimed input is assigned to the current user
	// FIXME: is per-application?
	if (Ev.FirstSeen)
	{
		if (CurrentUserID.IsValid())
			GetUserInput(CurrentUserID)->ConnectToDevice(Ev.Device.Get());
		else
			UnclaimedInput->ConnectToDevice(Ev.Device.Get());
	}

	// Probably more correct way:
	/*
	// When a new input device is connected, it becomes an unclaimed input source.
	// It can be assigned to an user later.
	if (Ev.FirstSeen)
		UnclaimedInput->ConnectToDevice(Ev.Device.Get());

	and then forward this event to client
	*/

	OK;
}
//---------------------------------------------------------------------

bool CApplication::OnInputDeviceRemoved(::Events::CEventDispatcher* pDispatcher, const ::Events::CEventBase& Event)
{
	const Event::InputDeviceRemoved& Ev = static_cast<const Event::InputDeviceRemoved&>(Event);

	// FIXME: remove this method if no action required

	OK;
}
//---------------------------------------------------------------------

}
