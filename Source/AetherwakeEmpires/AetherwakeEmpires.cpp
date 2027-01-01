#include "AetherwakeEmpires.h"

#include "Misc/CommandLine.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogAetherwakeEmpires);

namespace
{
	/**
	 * Git Bash rewrites a positional /Game/Maps/... argument into a Windows path under its
	 * own folder before Unreal starts. Restore the package path before the engine opens
	 * the startup map, so direct editor and game launches do not show a missing-map prompt.
	 */
	FString RestoreGameMapPaths(const FString& CommandLine)
	{
		static const FString Marker(TEXT("/Game/Maps/"));
		FString Result;
		Result.Reserve(CommandLine.Len());

		int32 Index = 0;
		const int32 Length = CommandLine.Len();
		while (Index < Length)
		{
			const int32 TokenStart = Index;
			TCHAR Quote = 0;
			while (Index < Length)
			{
				const TCHAR Ch = CommandLine[Index];
				if (Quote != 0)
				{
					if (Ch == Quote)
					{
						Quote = 0;
					}
					++Index;
				}
				else if (Ch == TEXT('"') || Ch == TEXT('\''))
				{
					Quote = Ch;
					++Index;
				}
				else if (FChar::IsWhitespace(Ch))
				{
					break;
				}
				else
				{
					++Index;
				}
			}

			FString Token = CommandLine.Mid(TokenStart, Index - TokenStart);
			if (!Token.IsEmpty())
			{
				TCHAR WrappingQuote = 0;
				FString Value = Token;
				if (Value.Len() >= 2 && (Value[0] == TEXT('"') || Value[0] == TEXT('\''))
					&& Value[Value.Len() - 1] == Value[0])
				{
					WrappingQuote = Value[0];
					Value = Value.Mid(1, Value.Len() - 2);
				}

				FString Prefix;
				bool bIsMapValue = true;
				if (Value.StartsWith(TEXT("-")))
				{
					int32 EqualsIndex = INDEX_NONE;
					if (Value.FindChar(TEXT('='), EqualsIndex))
					{
						Prefix = Value.Left(EqualsIndex + 1);
						Value = Value.Mid(EqualsIndex + 1);
						bIsMapValue = Prefix.LeftChop(1).Equals(TEXT("-map"), ESearchCase::IgnoreCase);
					}
					else
					{
						bIsMapValue = false;
					}
				}

				if (bIsMapValue)
				{
					const int32 MarkerIndex = Value.Find(Marker, ESearchCase::IgnoreCase);
					if (MarkerIndex > 0)
					{
						Value = Value.Mid(MarkerIndex);
						Token = Prefix + Value;
						if (WrappingQuote != 0)
						{
							Token = FString::Chr(WrappingQuote) + Token + FString::Chr(WrappingQuote);
						}
					}
				}
			}

			Result += Token;
			while (Index < Length && FChar::IsWhitespace(CommandLine[Index]))
			{
				Result.AppendChar(CommandLine[Index]);
				++Index;
			}
		}
		return Result;
	}

	class FAetherwakeEmpiresModule : public FDefaultGameModuleImpl
	{
	public:
		virtual void StartupModule() override
		{
			FDefaultGameModuleImpl::StartupModule();
			const FString CommandLine(FCommandLine::Get());
			const FString FixedCommandLine = RestoreGameMapPaths(CommandLine);
			if (!FixedCommandLine.Equals(CommandLine))
			{
				FCommandLine::Set(*FixedCommandLine);
				UE_LOG(LogAetherwakeEmpires, Display, TEXT("[Launch] Restored a rewritten map path: %s"), *FixedCommandLine);
			}
		}
	};
}

IMPLEMENT_PRIMARY_GAME_MODULE(FAetherwakeEmpiresModule, AetherwakeEmpires, "AetherwakeEmpires");
