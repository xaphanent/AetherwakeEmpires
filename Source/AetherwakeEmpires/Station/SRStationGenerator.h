#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
#include "Station/SRStationAudioComponent.h"
#include "SRStationGenerator.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class UBoxComponent;
class UPointLightComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class ANavMeshBoundsVolume;
class APointLight;
class ASRBatteryPickup;
class ASRLootCrate;
class ASRWeaponBench;
class ASRCoverActor;
class ASRStationObjective;
class UMeshComponent;

/** One collision part (floor, wall, ceiling or cover box) sent to clients. */
USTRUCT()
struct FSRStationPartSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	FVector Center = FVector::ZeroVector;

	UPROPERTY()
	FVector Extent = FVector::ZeroVector;

	UPROPERTY()
	bool bWall = false;

	UPROPERTY()
	bool bCover = false;
};

/** Closed position and yaw of one blast door, sent to clients with the station geometry. */
USTRUCT()
struct FSRStationAirlockDoorSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	FVector BaseLocation = FVector::ZeroVector;

	UPROPERTY()
	float Yaw = 0.0f;
};

/** One station point light, sent to clients with the station geometry. */
USTRUCT()
struct FSRStationLightSnapshot
{
	GENERATED_BODY()

	/** Light position in the generator actor space. */
	UPROPERTY()
	FVector Center = FVector::ZeroVector;

	UPROPERTY()
	float Intensity = 0.0f;

	UPROPERTY()
	float Radius = 0.0f;

	UPROPERTY()
	FLinearColor Color = FLinearColor::White;

	UPROPERTY()
	bool bFlicker = false;
};

/** Complete station collision geometry, replicated from the host to every client. */
USTRUCT()
struct FSRStationGeometrySnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Seed = 0;

	UPROPERTY()
	int32 Rooms = 0;

	UPROPERTY()
	int32 Corridors = 0;

	UPROPERTY()
	bool bCorporate = false;

	UPROPERTY()
	TArray<FSRStationPartSnapshot> Parts;

	UPROPERTY()
	TArray<FSRStationAirlockDoorSnapshot> AirlockDoors;

	UPROPERTY()
	TArray<FSRStationLightSnapshot> StationLights;
};

/**
 * Modular kit builder. It takes a station layout and puts it in the world with engine primitives
 * only: one floor and one ceiling per room, walls with a gap at every door, a floor per corridor,
 * one box per cover piece, and ceiling point lights in every room and corridor. Every part it
 * makes is recorded, so the seed check can test the built station and not just the layout numbers.
 */
UCLASS()
class AETHERWAKEEMPIRES_API ASRStationGenerator : public AActor
{
	GENERATED_BODY()

public:
	ASRStationGenerator();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Build this seed at BeginPlay. The station map sets this on its placed generator. */
	UPROPERTY(EditAnywhere, Category = "Station")
	int32 Seed = 100;

	UPROPERTY(EditAnywhere, Category = "Station")
	bool bBuildOnBeginPlay = false;

	/** Corporate stations use normal white power and clean rooms. Derelict stations use creepy low light. */
	UPROPERTY(EditAnywhere, Category = "Station")
	bool bCorporate = false;

	/** Visual-only straight corridor overlay for seam review. It has no collision and no nav impact. */
	UPROPERTY(EditAnywhere, Category = "Station")
	bool bVisualCorridorPass = true;

	/** Visual-only 500 cm room panel prototype. It has no collision and no nav impact. */
	UPROPERTY(EditAnywhere, Category = "Station")
	bool bVisualRoomPass = true;

	/** Place the 800 x 800 x 400 cm cargo bay shell in rooms with the Cargo role. */
	UPROPERTY(EditAnywhere, Category = "Station")
	bool bVisualCargoBayPass = true;

	/** Place Biome_Reactor in rooms with the Reactor role at the scanned fit scale and offset. */
	UPROPERTY(EditAnywhere, Category = "Station")
	bool bVisualReactorPass = true;

	/** Visual-only review chain with a cross junction and an airlock, staged beside the station. */
	UPROPERTY(EditAnywhere, Category = "Station")
	bool bVisualKitReviewPass = false;

	/** Local Y of the kit review chain centre, north of the generated station. */
	static constexpr float KitReviewCenterY = 12000.0f;

	/** Airlock blast door bottom height above the cell floor, in cm. */
	static constexpr float AirlockDoorFloorOffsetCm = 5.0f;
	/** How far the blast door slides up when it opens, in cm. */
	static constexpr float AirlockDoorSlideCm = 430.0f;
	/** A Marine within this 2D distance of an airlock door opens it, in cm. */
	static constexpr float AirlockDoorOpenDistanceCm = 380.0f;
	/** Door motion speed in open fraction per second (0 closed, 1 open). */
	static constexpr float AirlockDoorSpeedAlpha = 2.5f;

	/** Destroy the old parts and build the given layout at this actor's place in the world. */
	void BuildLayout(const SRStation::FLayout& Layout);

	int32 GetBuiltSeed() const { return BuiltSeed; }

	/** Parts from the last BuildLayout call, in world space. */
	const TArray<SRStation::FPart>& GetBuiltParts() const { return BuiltParts; }

	int32 GetRoomCount() const { return RoomCount; }
	int32 GetCorridorCount() const { return CorridorCount; }
	int32 GetLightCount() const { return Lights.Num(); }
	int32 GetFlickerLightCount() const { return FlickerLights.Num(); }
	bool IsCorporate() const { return bCorporate; }

	/** World positions of the registered point lights from the last BuildLayout call. */
	TArray<FVector> GetLightWorldLocations() const;

	/** Colors of the registered point lights from the last BuildLayout call. */
	TArray<FLinearColor> GetLightColors() const;

	/** Base intensity of the registered point lights (flicker lamps report their un-flickered base). */
	TArray<float> GetLightBaseIntensities() const;

	/** Attenuation radius of the registered point lights, in cm. */
	TArray<float> GetLightRadii() const;

	/** Indices into the station light list of the flicker lamps, in flicker order. */
	TArray<int32> GetFlickerLightIndices() const;

	/** Current intensity of each flicker lamp, in flicker order. */
	TArray<float> GetFlickerLightIntensities() const;

	/** Base intensity of each flicker lamp, in flicker order. */
	TArray<float> GetFlickerLightBaseIntensities() const;

	/** Valid battery pickups left in the station. */
	int32 GetBatteryPickupCount() const;

	/** Valid weapon benches in the station. */
	int32 GetWeaponBenchCount() const;
	TArray<FVector> GetWeaponBenchWorldLocations() const;

	/** Searchable loot crates in the station. */
	const TArray<TObjectPtr<ASRLootCrate>>& GetLootCrates() const { return LootCrates; }
	int32 GetLootCrateCount() const;
	TArray<FVector> GetLootCrateWorldLocations() const;

	/** One mission objective per generated room on an active sector mission. */
	const TArray<TObjectPtr<ASRStationObjective>>& GetStationObjectives() const { return StationObjectives; }
	int32 GetStationObjectiveCount() const;
	int32 GetCompletedStationObjectiveCount() const;
	TArray<FVector> GetStationObjectiveWorldLocations() const;

	/** Enterable ASRCoverActor actors spawned for the layout cover pieces. */
	const TArray<TObjectPtr<ASRCoverActor>>& GetCoverActors() const { return CoverActors; }

	/** Give a station cover actor the station tint material and cover tags for this station kind. */
	void ApplyStationCoverLook(ASRCoverActor* Cover, bool bCorporateLook);

	/** Visual-only corridor mesh components from the last BuildLayout call. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetVisualCorridorMeshes() const { return VisualCorridorMeshes; }
	int32 GetVisualCorridorMeshCount() const { return VisualCorridorMeshes.Num(); }

	/** Visual-only kit review components from the last BuildLayout call. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetKitReviewMeshes() const { return KitReviewMeshes; }

	/** Blast door components placed in live airlock corridor cells. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetAirlockDoors() const { return AirlockDoors; }
	int32 GetAirlockDoorCount() const { return AirlockDoors.Num(); }
	/** Open fraction of one blast door: 0 is closed, 1 is fully raised. */
	float GetAirlockDoorOpenAlpha(int32 Index = 0) const;
	/** Audio component that plays station sound cues. */
	USRStationAudioComponent* GetStationAudio() const { return StationAudio; }

	/** Closed blast door review components staged with the kit review chain. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetKitReviewDoorMeshes() const { return KitReviewDoorMeshes; }

	/** Cargo bay shell components placed in Cargo rooms. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetVisualCargoBayMeshes() const { return VisualCargoBayMeshes; }
	int32 GetVisualCargoBayMeshCount() const { return VisualCargoBayMeshes.Num(); }

	/** Reactor components placed in Reactor rooms. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetVisualReactorMeshes() const { return VisualReactorMeshes; }
	int32 GetVisualReactorMeshCount() const { return VisualReactorMeshes.Num(); }

	/** Visual-only room floor, ceiling, wall and door-frame panel components. */
	const TArray<TObjectPtr<UInstancedStaticMeshComponent>>& GetVisualRoomMeshes() const { return VisualRoomMeshes; }
	int32 GetVisualRoomMeshCount() const { return VisualRoomMeshes.Num(); }
	/** Total room panel instances across the instanced room panel components. */
	int32 GetVisualRoomInstanceCount() const;

	/** Visual-only alien growth and claw damage meshes from the last BuildLayout call. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetDamageMeshes() const { return DamageMeshes; }
	int32 GetDamageMeshCount() const { return DamageMeshes.Num(); }

	/**
	 * Deterministic summary of the visual passes: corridor kit parts, room panel instances, cargo
	 * bay shells, reactors, alien damage meshes, station props, blood splat meshes, grime meshes
	 * and a hash of their positions in generator local space. The host and a client that rebuilt
	 * the same seed produce the same text.
	 */
	FString GetVisualSignature() const;

	/** Blood splats on walls, drips and pools in the last BuildLayout call. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetBloodSplatMeshes() const { return BloodSplats; }
	int32 GetBloodSplatCount() const { return BloodSplats.Num(); }

	/** Rust and grime decal components in the last BuildLayout call (derelict stations only). */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetGrimeMeshes() const { return GrimeMeshes; }
	int32 GetGrimeMeshCount() const { return GrimeMeshes.Num(); }

	/** Station furniture components (lockers, crates, terminals, tables, chairs and more). */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetStationPropMeshes() const { return StationPropMeshes; }
	int32 GetStationPropCount() const { return StationPropMeshes.Num(); }

	/** World positions of the valid battery pickups from the last BuildLayout call. */
	TArray<FVector> GetBatteryPickupWorldLocations() const;

	/** Spawn a navmesh bounds volume and a box that covers the given layout. */
	ANavMeshBoundsVolume* AddNavMeshBounds(const SRStation::FLayout& Layout);

	/** Gather the placed navigation bounds and run a synchronous navmesh build. */
	bool BuildNavMesh();

protected:
	UFUNCTION()
	void OnRep_GeometrySnapshot();
	UFUNCTION()
	void OnRep_AirlockDoorAlphas();
	UFUNCTION(NetMulticast, Reliable)
	void MulticastPlayAirlockDoorCue(ESRStationSoundEvent Event);
	/** Load the station kit, biome and prop meshes at runtime. The class constructor does not load them. */
	void LoadStationMeshes();
	void RebuildPartsFromGeometrySnapshot();
	void RebuildLightsFromGeometrySnapshot();
	void RebuildVisualPassesFromSeed();
	void ClearVisualPasses();
	void ClearParts();
	void AddBox(const FVector& Center, const FVector& Extent, bool bWall, bool bCover);
	void AddVisualCorridorPass(const SRStation::FLayout& Layout);
	void AddKitReviewPass();
	UStaticMeshComponent* SpawnAirlockDoor(const FVector& WorldBaseLocation, float WorldYaw, bool bReview);
	void UpdateAirlockDoors(float DeltaSeconds);
	void ApplyAirlockDoorPose(UStaticMeshComponent* Door, const FVector& BaseLocation, float Alpha);
	void AddVisualRoomPass(const SRStation::FLayout& Layout);
	void AddVisualCargoBayPass(const SRStation::FLayout& Layout);
	void AddVisualReactorPass(const SRStation::FLayout& Layout);
	void AddAlienDamagePass(const SRStation::FLayout& Layout);
	UMaterialInstanceDynamic* GetSurfaceTint(int32 Index);
	UMaterialInstanceDynamic* GetDamageTint(int32 Index);
	void AddAlienBlob(const FVector& Center, const FVector& Scale, float Yaw, int32 ColorIndex, const FName& Tag);
	void AddAlienSlash(const FVector& Center, float Yaw, float Length, float Width);
	void AddLight(const FVector& Center, float Intensity, float Radius, const FLinearColor& Color);
	UPointLightComponent* SpawnStationLight(const FVector& Center, float Intensity, float Radius, const FLinearColor& Color, bool bFlicker);
	void SpawnBatteryPickup(const FVector& LocalLocation);
	void SpawnWeaponBench(const FVector& LocalLocation);
	void SpawnLootCrate(const FVector& LocalLocation, int32 CrateIndex, const FString& Label);
	void SpawnStationObjective(const FVector& LocalLocation, const SRStation::FRoom& Room, int32 RoomIndex);
	void SpawnStationCover(const SRStation::FLayout& Layout, int32 PieceIndex);
	void AddBloodSplatsPass(const SRStation::FLayout& Layout);
	void AddGrimePass(const SRStation::FLayout& Layout);
	void AddStationPropsPass(const SRStation::FLayout& Layout, const TArray<FVector>& Taken);
	UMaterialInstanceDynamic* GetDerelictSurfaceTint(int32 Index);
	UMaterialInstanceDynamic* GetGrimeTint(int32 Index);
	UMaterialInstanceDynamic* GetBloodTint(int32 Index);
	UMaterialInstanceDynamic* GetGrimeKitMaterial(UMaterialInterface* Source, int32 SurfaceRole);
	UMaterialInstanceDynamic* CreateGritMaterial(const FLinearColor& BaseColor, float TextureStrength, float RustStrength,
		float WearStrength, float Roughness, float Metallic, UMaterialInterface* SourceMaterial = nullptr);
	void ApplyDerelictKitSurface(UMeshComponent* Comp, int32 SurfaceRole, const FName& KitTag);
	UStaticMeshComponent* AddBloodBlob(const FVector& Center, const FVector& Scale, float Yaw, int32 ColorIndex, const FName& Tag);
	void AddBloodStreak(const FVector& Center, bool bWallNormalX, float Length, float Width, int32 ColorIndex);
	UStaticMeshComponent* AddGrimeBlob(const FVector& Center, const FVector& Scale, float Yaw, int32 ColorIndex, const FName& Tag);
	void AddGrimeStreak(const FVector& Center, bool bWallNormalX, float Length, float Width, int32 ColorIndex);
	UStaticMeshComponent* SpawnStationProp(UStaticMesh* Mesh, const FVector& LocalLocation, float Yaw, const FName& PropTag);

	enum class EStationProp : uint8
	{
		Locker,
		Crate,
		CargoContainer,
		Terminal,
		ConsoleDesk,
		Table,
		Chair,
		Workbench,
		Shelf,
		Bunk,
		MedCabinet,
		GalleyCounter,
		ServerRack,
		Barrel,
		AmmoCrate,
		Medkit,
		FloorLamp,
		PipeBundle,
		WallTerminal
	};
	UStaticMesh* GetStationPropMesh(EStationProp Prop) const;
	static FVector StationPropSize(EStationProp Prop);
	static const TCHAR* StationPropName(EStationProp Prop);
	void PlaceRoomProps(const SRStation::FLayout& Layout, int32 RoomIndex, TArray<FVector>& PropSpots, const TArray<FVector>& Taken);

	UPROPERTY(ReplicatedUsing = OnRep_GeometrySnapshot)
	FSRStationGeometrySnapshot GeometrySnapshot;

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CubeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualCorridorMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualCornerMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualTeeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualCrossMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualAirlockMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualAirlockDoorMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualCargoBayMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualReactorMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualFloorPanelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualCeilingPanelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualWallPanelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualDoorFrameMesh;

	/**
	 * Soft references to the station kit, biome and prop meshes. The constructor sets only these
	 * paths; a soft path does not load the asset, so the class default object does not load or
	 * lock the mesh packages when the editor starts. LoadStationMeshes loads them on demand into
	 * the hard mesh members above.
	 */
	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftCorridorStraight;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftCorridorCorner;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftJunctionT;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftJunctionCross;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftAirlock;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftAirlockDoor;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftCargoBay;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftReactor;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftFloorPanel;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftCeilingPanel;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftWallBulkhead;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftWallDoorFrame;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropLocker;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropCrate;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropCargoContainer;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropTerminal;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropConsoleDesk;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropTable;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropChair;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropWorkbench;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropShelf;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropBunk;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropMedCabinet;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropGalleyCounter;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropServerRack;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropBarrel;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropAmmoCrate;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropMedkit;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropFloorLamp;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropPipeBundle;

	UPROPERTY()
	TSoftObjectPtr<UStaticMesh> SoftPropWallTerminal;

	UPROPERTY()
	TObjectPtr<UStaticMesh> SphereMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> TintBaseMaterial;
	/** Project surface material (M_SR_Surface) used for mottled rust on derelict kit, covers and stains. */
	TObjectPtr<UMaterialInterface> GritBaseMaterial;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> SurfaceTintMaterials;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> DamageTintMaterials;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> VisualCorridorMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> KitReviewMeshes;

	UPROPERTY()
	TArray<TObjectPtr<APointLight>> KitReviewLights;

	UPROPERTY()
	TObjectPtr<USRStationAudioComponent> StationAudio;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> AirlockDoors;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> KitReviewDoorMeshes;

	TArray<FVector> AirlockDoorClosedLocations;
	/** Open fraction of each blast door: 0 is closed, 1 is fully raised. Replicated to clients. */
	UPROPERTY(ReplicatedUsing = OnRep_AirlockDoorAlphas)
	TArray<float> AirlockDoorAlphas;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> VisualCargoBayMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> VisualReactorMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> VisualRoomMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> DamageMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> BloodSplats;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> GrimeMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> StationPropMeshes;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropLockerMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropCrateMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropCargoContainerMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropTerminalMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropConsoleDeskMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropTableMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropChairMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropWorkbenchMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropShelfMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropBunkMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropMedCabinetMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropGalleyCounterMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropServerRackMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropBarrelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropAmmoCrateMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropMedkitMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropFloorLampMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropPipeBundleMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PropWallTerminalMesh;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> DerelictSurfaceTintMaterials;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> GrimeTintMaterials;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> BloodTintMaterials;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> GrimeKitMaterials;

	TArray<FName> GrimeKitSources;

	UPROPERTY()
	TArray<TObjectPtr<UPointLightComponent>> Lights;

	UPROPERTY()
	TArray<TObjectPtr<ASRBatteryPickup>> BatteryPickups;

	UPROPERTY()
	TArray<TObjectPtr<ASRWeaponBench>> WeaponBenches;

	UPROPERTY()
	TArray<TObjectPtr<ASRLootCrate>> LootCrates;

	UPROPERTY()
	TArray<TObjectPtr<ASRStationObjective>> StationObjectives;

	UPROPERTY()
	TArray<TObjectPtr<ASRCoverActor>> CoverActors;

	UPROPERTY()
	TObjectPtr<ANavMeshBoundsVolume> NavBoundsVolume;

	UPROPERTY()
	TObjectPtr<UBoxComponent> NavBoundsBox;

	struct FFlickerLight
	{
		UPointLightComponent* Light = nullptr;
		float BaseIntensity = 0.0f;
		float Phase = 0.0f;
		float Speed = 0.0f;
		float ShimmerPhase = 0.0f;
		float DipAmount = 0.12f;
	};
	TArray<FFlickerLight> FlickerLights;
	TArray<SRStation::FPart> BuiltParts;
	int32 BuiltSeed = 0;
	int32 LayoutSeedForCrates = 0;
	int32 RoomCount = 0;
	int32 CorridorCount = 0;
};
