#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Station/SRStationTypes.h"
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

	/** Valid battery pickups left in the station. */
	int32 GetBatteryPickupCount() const;

	/** Valid weapon benches in the station. */
	int32 GetWeaponBenchCount() const;
	TArray<FVector> GetWeaponBenchWorldLocations() const;

	/** Searchable loot crates in the station. */
	const TArray<TObjectPtr<ASRLootCrate>>& GetLootCrates() const { return LootCrates; }
	int32 GetLootCrateCount() const;
	TArray<FVector> GetLootCrateWorldLocations() const;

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
	/** Force every blast door open or return it to automatic proximity control. */
	void SetAirlockDoorsOpen(bool bOpen, bool bInstant = false);

	/** Closed blast door review components staged with the kit review chain. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetKitReviewDoorMeshes() const { return KitReviewDoorMeshes; }

	/** Cargo bay shell components placed in Cargo rooms. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetVisualCargoBayMeshes() const { return VisualCargoBayMeshes; }
	int32 GetVisualCargoBayMeshCount() const { return VisualCargoBayMeshes.Num(); }

	/** Visual-only room floor, ceiling, wall and door-frame panel components. */
	const TArray<TObjectPtr<UInstancedStaticMeshComponent>>& GetVisualRoomMeshes() const { return VisualRoomMeshes; }
	int32 GetVisualRoomMeshCount() const { return VisualRoomMeshes.Num(); }
	/** Total room panel instances across the instanced room panel components. */
	int32 GetVisualRoomInstanceCount() const;

	/** Visual-only alien growth and claw damage meshes from the last BuildLayout call. */
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetDamageMeshes() const { return DamageMeshes; }
	int32 GetDamageMeshCount() const { return DamageMeshes.Num(); }

	/** World positions of the valid battery pickups from the last BuildLayout call. */
	TArray<FVector> GetBatteryPickupWorldLocations() const;

	/** Spawn a navmesh bounds volume and a box that covers the given layout. */
	ANavMeshBoundsVolume* AddNavMeshBounds(const SRStation::FLayout& Layout);

	/** Gather the placed navigation bounds and run a synchronous navmesh build. */
	bool BuildNavMesh();

protected:
	UFUNCTION()
	void OnRep_GeometrySnapshot();
	void RebuildPartsFromGeometrySnapshot();
	void ClearParts();
	void AddBox(const FVector& Center, const FVector& Extent, bool bWall, bool bCover);
	void AddVisualCorridorPass(const SRStation::FLayout& Layout);
	void AddKitReviewPass();
	UStaticMeshComponent* SpawnAirlockDoor(const FVector& WorldBaseLocation, float WorldYaw, bool bReview);
	void UpdateAirlockDoors(float DeltaSeconds);
	void ApplyAirlockDoorPose(UStaticMeshComponent* Door, const FVector& BaseLocation, float Alpha);
	void AddVisualRoomPass(const SRStation::FLayout& Layout);
	void AddVisualCargoBayPass(const SRStation::FLayout& Layout);
	void AddAlienDamagePass(const SRStation::FLayout& Layout);
	UMaterialInstanceDynamic* GetSurfaceTint(int32 Index);
	UMaterialInstanceDynamic* GetDamageTint(int32 Index);
	void AddAlienBlob(const FVector& Center, const FVector& Scale, float Yaw, int32 ColorIndex, const FName& Tag);
	void AddAlienSlash(const FVector& Center, float Yaw, float Length, float Width);
	void AddLight(const FVector& Center, float Intensity, float Radius, const FLinearColor& Color);
	void SpawnBatteryPickup(const FVector& LocalLocation);
	void SpawnWeaponBench(const FVector& LocalLocation);
	void SpawnLootCrate(const FVector& LocalLocation, int32 CrateIndex, const FString& Label);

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
	TObjectPtr<UStaticMesh> VisualFloorPanelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualCeilingPanelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualWallPanelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> VisualDoorFrameMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> SphereMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> TintBaseMaterial;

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
	TArray<TObjectPtr<UStaticMeshComponent>> AirlockDoors;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> KitReviewDoorMeshes;

	TArray<FVector> AirlockDoorClosedLocations;
	TArray<float> AirlockDoorAlphas;
	bool bAirlockDoorsForcedOpen = false;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> VisualCargoBayMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> VisualRoomMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> DamageMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UPointLightComponent>> Lights;

	UPROPERTY()
	TArray<TObjectPtr<ASRBatteryPickup>> BatteryPickups;

	UPROPERTY()
	TArray<TObjectPtr<ASRWeaponBench>> WeaponBenches;

	UPROPERTY()
	TArray<TObjectPtr<ASRLootCrate>> LootCrates;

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
