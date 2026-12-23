param([Parameter(Mandatory=$true)][string]$Compiler)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$shader=Join-Path $root 'shaders/vulkan'
$variants=@(
    @('pt.rgen','rgen','pt-mask.rgen.spv','-DIRIS_ALPHA_MASK=1'),
    @('pt.rgen','rgen','pt-mask.indexed.rgen.spv','-DIRIS_ALPHA_MASK=1','-DIRIS_PT_INDEXED=1'),
    @('pt-mask.rahit','rahit','pt-mask.rahit.spv'),
    @('pt-guides.comp','comp','pt-guides-mask.comp.spv','-DIRIS_ALPHA_MASK=1'),
    @('pt-guides.comp','comp','pt-guides-mask.indexed.comp.spv','-DIRIS_ALPHA_MASK=1','-DIRIS_PT_INDEXED=1'),
    @('raster.frag','frag','rayquery-mask.frag.spv','-DIRIS_ALPHA_MASK=1','-DIRIS_RAY_QUERY=1')
)
foreach($variant in $variants){
    $arguments=@('-V','--target-env','vulkan1.2','-S',$variant[1],('-I'+$shader))
    if($variant.Count -gt 3){$arguments+=$variant[3..($variant.Count-1)]}
    & $Compiler @arguments (Join-Path $shader $variant[0]) -o (Join-Path $shader $variant[2])
    if($LASTEXITCODE -ne 0){throw ('Shader compilation failed: '+$variant[2])}
}
