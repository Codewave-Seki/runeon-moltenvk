// Before-and-after probe of the patches that a small program can observe. Loads a libMoltenVK.dylib directly.
// usage: probe <dylib> draw | off | null | write <cache file> | read <cache file> | defer <cache file> | fail | destroy <cache file>
//        | identity <cache file> | parallel <cache file> | macro
// PROBE_METAL_SHADER_CACHE selects the directory of Metal's shader cache, which must exist.
// Prints PASS or FAIL per check; the exit code is 0 only if every check passed. See run.sh.

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using std::string;
using std::vector;

#define FUNCTIONS(X) \
	X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceProperties) X(vkGetDeviceQueue) X(vkCreateShaderModule) X(vkCreatePipelineLayout) X(vkCreateGraphicsPipelines) \
	X(vkCreateImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkBindImageMemory) X(vkCreateImageView) X(vkCreateBuffer) \
	X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) \
	X(vkEndCommandBuffer) X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCreateRenderPass) X(vkCreateFramebuffer) \
	X(vkCmdBeginRenderPass) X(vkCmdNextSubpass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw) \
	X(vkCmdDrawIndexed) X(vkCmdDrawIndirect) X(vkCmdDrawIndexedIndirect) X(vkCmdDispatch) X(vkCmdDispatchIndirect) X(vkCmdBindVertexBuffers) \
	X(vkCmdBindIndexBuffer) X(vkCmdCopyImageToBuffer) X(vkCreatePipelineCache) X(vkGetPipelineCacheData) X(vkMergePipelineCaches) X(vkDestroyPipelineCache) X(vkDestroyDevice) \
	X(vkCreateDebugUtilsMessengerEXT)
#define DECLARE(name) static PFN_##name name;
FUNCTIONS(DECLARE)

static VkInstance instance;
static VkPhysicalDevice physicalDevice;
static VkDevice device;
static VkQueue queue;
static VkCommandPool commandPool;
static VkPipelineLayout layout;
static VkPhysicalDeviceMemoryProperties memoryProperties;
static int failures, retries;	// retries: warnings that a pipeline is compiled again
static int skips;				// Warnings that a command is skipped for a null pipeline

// The start of MoltenVK's MVKPerformanceStatistics, which vkGetPerformanceStatisticsMVK copies as far as asked.
struct Tracker { uint32_t count; double latest, previous, average, minimum, maximum; };
struct Stats { Tracker hashShaderCode, spirvToMSL, mslCompile; };
static VkResult (*getStats)(VkDevice, Stats*, size_t*);
static Stats stats() {
	Stats s = {};
	size_t n = sizeof(s);
	getStats(device, &s, &n);
	return s;
}
static uint32_t compiles() { return stats().mslCompile.count; }		// MSL compiled into a MTLLibrary
static double compileTime() { Stats s = stats(); return s.mslCompile.average * s.mslCompile.count; }	// In milliseconds
static uint32_t conversions() { return stats().spirvToMSL.count; }	// SPIR-V converted to MSL

static void check(const string& name, bool ok) {
	printf("%s  %s\n", ok ? "PASS" : "FAIL", name.c_str());
	failures += !ok;
}

#pragma mark Shaders

// Assembles the subset of SPIR-V text that the shaders below use. Enumerants are numbers, except those in the table.
static vector<uint32_t> assemble(const string& text) {
	struct Op { uint32_t code; int result; };	// result: 0 = none, 1 = ID, 2 = type and ID
	static const std::map<string, Op> ops = {
		{"OpCapability", {17, 0}}, {"OpMemoryModel", {14, 0}}, {"OpEntryPoint", {15, 0}}, {"OpExecutionMode", {16, 0}}, {"OpDecorate", {71, 0}},
		{"OpMemberDecorate", {72, 0}}, {"OpTypeVoid", {19, 1}}, {"OpTypeBool", {20, 1}}, {"OpTypeInt", {21, 1}}, {"OpTypeFloat", {22, 1}},
		{"OpTypeVector", {23, 1}}, {"OpTypeArray", {28, 1}}, {"OpTypeStruct", {30, 1}}, {"OpTypePointer", {32, 1}}, {"OpTypeFunction", {33, 1}},
		{"OpConstant", {43, 2}}, {"OpSpecConstant", {50, 2}}, {"OpConstantComposite", {44, 2}}, {"OpConstantNull", {46, 2}}, {"OpFunction", {54, 2}}, {"OpFunctionParameter", {55, 2}},
		{"OpFunctionEnd", {56, 0}}, {"OpFunctionCall", {57, 2}}, {"OpVariable", {59, 2}}, {"OpLoad", {61, 2}}, {"OpStore", {62, 0}}, {"OpCopyMemory", {63, 0}},
		{"OpAccessChain", {65, 2}}, {"OpCompositeConstruct", {80, 2}}, {"OpCompositeExtract", {81, 2}}, {"OpConvertFToU", {109, 2}},
		{"OpConvertUToF", {112, 2}}, {"OpConvertSToF", {111, 2}}, {"OpBitcast", {124, 2}}, {"OpFNegate", {127, 2}}, {"OpFAdd", {129, 2}},
		{"OpSelect", {169, 2}}, {"OpIEqual", {170, 2}}, {"OpULessThan", {176, 2}}, {"OpShiftLeftLogical", {196, 2}}, {"OpBitwiseOr", {197, 2}},
		{"OpBitwiseXor", {198, 2}}, {"OpNot", {200, 2}}, {"OpSelectionMerge", {247, 0}}, {"OpLabel", {248, 1}}, {"OpBranch", {249, 0}},
		{"OpBranchConditional", {250, 0}}, {"OpKill", {252, 0}}, {"OpReturn", {253, 0}},
	};
	static const std::map<string, uint32_t> enums = {
		{"Shader", 1}, {"Tessellation", 3}, {"Logical", 0}, {"GLSL450", 1}, {"Vertex", 0}, {"TessControl", 1}, {"TessEval", 2}, {"Fragment", 4},
		{"OriginUpperLeft", 7}, {"Triangles", 22}, {"SpacingEqual", 1}, {"VertexOrderCcw", 5}, {"OutputVertices", 26}, {"RelaxedPrecision", 0},
		{"SpecId", 1}, {"Block", 2}, {"BuiltIn", 11}, {"Flat", 14}, {"Patch", 15}, {"Location", 30}, {"Component", 31}, {"Index", 32}, {"Position", 0},
		{"InvocationId", 8}, {"TessLevelOuter", 11}, {"TessLevelInner", 12}, {"TessCoord", 13}, {"FragCoord", 15}, {"SampleMask", 20}, {"VertexIndex", 42},
		{"Input", 1}, {"Output", 3}, {"Private", 6}, {"None", 0},
	};
	vector<uint32_t> code = {0x07230203, 0x00010300, 0, 0, 0};
	std::map<string, uint32_t> ids;
	auto id = [&](const string& name) { return ids.emplace(name, uint32_t(ids.size() + 1)).first->second; };
	std::istringstream lines(text);
	for (string line; std::getline(lines, line); ) {
		std::istringstream tokens(line);
		vector<string> t;
		for (string token; tokens >> token; ) { t.push_back(token); }
		if (t.empty()) { continue; }
		string result;
		if (t.size() > 2 && t[1] == "=") { result = t[0]; t.erase(t.begin(), t.begin() + 2); }
		auto op = ops.find(t[0]);
		if (op == ops.end() || (op->second.result != 0) == result.empty()) { printf("bad line: %s\n", line.c_str()); exit(2); }
		size_t start = code.size();
		code.push_back(op->second.code);
		if (op->second.result == 1) { code.push_back(id(result)); }
		for (size_t i = 1; i < t.size(); i++) {
			const string& token = t[i];
			if (token[0] == '%') {
				code.push_back(id(token));
			} else if (token[0] == '"') {
				string s = token.substr(1, token.size() - 2);
				s.resize((s.size() / 4 + 1) * 4);
				size_t at = code.size();
				code.resize(at + s.size() / 4);
				memcpy(&code[at], s.data(), s.size());
			} else if (isdigit(token[0]) && token.find('.') != string::npos) {
				float f = std::stof(token);
				code.push_back(0);
				memcpy(&code.back(), &f, 4);
			} else if (isdigit(token[0])) {
				code.push_back(uint32_t(std::stoul(token, nullptr, 0)));
			} else if (enums.count(token)) {
				code.push_back(enums.at(token));
			} else {
				printf("bad token: %s in %s\n", token.c_str(), line.c_str());
				exit(2);
			}
			if (i == 1 && op->second.result == 2) { code.push_back(id(result)); }
		}
		code[start] |= uint32_t(code.size() - start) << 16;
	}
	code[3] = uint32_t(ids.size() + 1);
	return code;
}

static VkShaderModule shader(const string& text) {
	auto code = assemble(text);
	VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
	info.codeSize = code.size() * 4;
	info.pCode = code.data();
	VkShaderModule module = VK_NULL_HANDLE;
	vkCreateShaderModule(device, &info, nullptr, &module);
	return module;
}

static const string types = R"(
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%f = OpTypeFloat 32
%u = OpTypeInt 32 0
%i = OpTypeInt 32 1
%f2 = OpTypeVector %f 2
%f3 = OpTypeVector %f 3
%u2 = OpTypeVector %u 2
%f4 = OpTypeVector %f 4
%u4 = OpTypeVector %u 4
%i4 = OpTypeVector %i 4
%of = OpTypePointer Output %f
%ou = OpTypePointer Output %u
%oi = OpTypePointer Output %i
%of4 = OpTypePointer Output %f4
%ou4 = OpTypePointer Output %u4
%oi4 = OpTypePointer Output %i4
%if = OpTypePointer Input %f
%ii = OpTypePointer Input %i
%iu2 = OpTypePointer Input %u2
%if3 = OpTypePointer Input %f3
%if4 = OpTypePointer Input %f4
%iu4 = OpTypePointer Input %u4
%ii4 = OpTypePointer Input %i4
%f_0 = OpConstant %f 0.0
%f_h = OpConstant %f 0.5
%f_1 = OpConstant %f 1.0
%f_3 = OpConstant %f 3.0
%u_0 = OpConstant %u 0
%u_1 = OpConstant %u 1
%u_2 = OpConstant %u 2
%u_3 = OpConstant %u 3
%u_4 = OpConstant %u 4
%u_20 = OpConstant %u 20
%u_26 = OpConstant %u 26
%u_32 = OpConstant %u 32
%u_48 = OpConstant %u 48
%u_lo = OpConstant %u 0x12345
%u_x = OpConstant %u 0x5a5a5a5a
%i_1 = OpConstant %i 1
%i_2 = OpConstant %i 2
%half = OpConstantComposite %f4 %f_h %f_h %f_h %f_1
)";

// A full-screen triangle.
static string vertex(const string& interface, const string& decorations, const string& variables, const string& body) {
	return "OpCapability Shader\nOpMemoryModel Logical GLSL450\nOpEntryPoint Vertex %main \"main\" %pos %index " + interface + "\n"
		"OpDecorate %pos BuiltIn Position\nOpDecorate %index BuiltIn VertexIndex\n" + decorations + types + variables + R"(
		%pos = OpVariable %of4 Output
		%index = OpVariable %ii Input
		%main = OpFunction %void None %fn
		%start = OpLabel
		%vi = OpLoad %i %index
		%is1 = OpIEqual %bool %vi %i_1
		%is2 = OpIEqual %bool %vi %i_2
		%neg = OpFNegate %f %f_1
		%px = OpSelect %f %is1 %f_3 %neg
		%py = OpSelect %f %is2 %f_3 %neg
		%p = OpCompositeConstruct %f4 %px %py %f_h %f_1
		OpStore %pos %p
		)" + body + "OpReturn\nOpFunctionEnd\n";
}

// Values that differ for each pixel: $V is a vector and $1 to $4 its components. The bits include NaNs and denormals.
// The kind is f, u or i, and replaces $K, as in %$K (scalar), %$K4 (vector), %o$K and %o$K4 (pointers to outputs).
static string fragment(char kind, const string& interface, const string& decorations, const string& variables, const string& body) {
	string code = "OpCapability Shader\nOpMemoryModel Logical GLSL450\nOpEntryPoint Fragment %main \"main\" %coord " + interface + "\n"
		"OpExecutionMode %main OriginUpperLeft\nOpDecorate %coord BuiltIn FragCoord\n" + decorations + types + R"(
		%coord = OpVariable %if4 Input
		)" + variables + R"(
		%main = OpFunction %void None %fn
		%start = OpLabel
		%c = OpLoad %f4 %coord
		%cx = OpCompositeExtract %f %c 0
		%cy = OpCompositeExtract %f %c 1
		%x = OpConvertFToU %u %cx
		%y = OpConvertFToU %u %cy
		%left = OpULessThan %bool %x %u_32
		%right = OpULessThan %bool %u_48 %x
		%xs = OpShiftLeftLogical %u %x %u_26
		%ys = OpShiftLeftLogical %u %y %u_20
		%xy = OpBitwiseOr %u %xs %ys
		%b1 = OpBitwiseOr %u %xy %u_lo
		%b2 = OpNot %u %b1
		%b3 = OpBitwiseXor %u %b1 %u_x
		%b4 = OpBitwiseXor %u %b2 %u_x
		%bits = OpCompositeConstruct %u4 %b1 %b2 %b3 %b4
		%vf = OpBitcast %f4 %bits
		%vi = OpBitcast %i4 %bits
		)" + body + "OpReturn\nOpFunctionEnd\n";
	for (int n = 1; n <= 4; n++) {
		string c = "%b" + std::to_string(n);
		string s = "%s" + std::to_string(n);
		string at = "$" + std::to_string(n);
		size_t used = code.find(at);
		for (size_t p; (p = code.find(at)) != string::npos; ) { code.replace(p, 2, kind == 'u' ? c : s); }
		if (used != string::npos && kind != 'u') {
			code.insert(code.find("%bits = "), s + " = OpBitcast %" + kind + " " + c + "\n");
		}
	}
	for (size_t p; (p = code.find("$V")) != string::npos; ) { code.replace(p, 2, kind == 'u' ? "%bits" : kind == 'i' ? "%vi" : "%vf"); }
	for (size_t p; (p = code.find("$K")) != string::npos; ) { code.replace(p, 2, 1, kind); }
	return code;
}

static const string outDecoration = "OpDecorate %o Location 0\n";
static const string outVariable = "%o = OpVariable %o$K4 Output\n";
static string store(char kind) { return fragment(kind, "%o", outDecoration, outVariable, "OpStore %o $V\n"); }

#pragma mark Pipelines and rendering

struct Options {
	string vs, fs, tcs, tes;
	vector<VkFormat> formats;
	bool attribute = false;		// Describes a float4 at location 0, from a buffer that holds 0.25
	VkFormat attributeFormat = VK_FORMAT_R32G32B32A32_SFLOAT;	// Of that attribute
	uint32_t stride = 16;		// Of its binding, and of binding 1
	uint32_t bindings = 1;		// 2 adds binding 1, from a buffer that holds 0.75
	vector<VkVertexInputAttributeDescription> moreAttributes;
	uint32_t writeMask = 0xf;
	bool blend = false;
	uint32_t samples = 1;
	bool resolve = false;
	VkRenderPass renderPass = VK_NULL_HANDLE;
	uint32_t subpass = 0;
	VkPipelineCache cache = VK_NULL_HANDLE;
	VkPipelineCreateFlags flags = 0;
	std::map<string, VkShaderModule>* modules = nullptr;	// Modules to share
	VkPipelineCreationFeedbackCreateInfo* feedback = nullptr;
	const VkSpecializationInfo* specialization = nullptr;	// Of the fragment stage
};

static VkResult createPipeline(const Options& o, VkPipeline* pipeline) {
	auto module = [&](const string& text) {
		if ( !o.modules ) { return shader(text); }
		auto& m = (*o.modules)[text];
		if ( !m ) { m = shader(text); }
		return m;
	};
	vector<VkPipelineShaderStageCreateInfo> stages;
	auto addStage = [&](VkShaderStageFlagBits stage, const string& text) {
		if (text.empty()) { return; }
		VkPipelineShaderStageCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
		info.stage = stage;
		info.module = module(text);
		info.pName = "main";
		if (stage == VK_SHADER_STAGE_FRAGMENT_BIT) { info.pSpecializationInfo = o.specialization; }
		stages.push_back(info);
	};
	addStage(VK_SHADER_STAGE_VERTEX_BIT, o.vs);
	addStage(VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, o.tcs);
	addStage(VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, o.tes);
	addStage(VK_SHADER_STAGE_FRAGMENT_BIT, o.fs);

	VkVertexInputBindingDescription binding[2] = {{0, o.stride, VK_VERTEX_INPUT_RATE_VERTEX}, {1, o.stride, VK_VERTEX_INPUT_RATE_VERTEX}};
	vector<VkVertexInputAttributeDescription> attributes = o.moreAttributes;
	attributes.insert(attributes.begin(), {0, 0, o.attributeFormat, 0});
	VkPipelineVertexInputStateCreateInfo vertexInput = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
	vertexInput.vertexBindingDescriptionCount = o.attribute ? o.bindings : 0;
	vertexInput.vertexAttributeDescriptionCount = o.attribute ? uint32_t(attributes.size()) : 0;
	vertexInput.pVertexBindingDescriptions = binding;
	vertexInput.pVertexAttributeDescriptions = attributes.data();
	VkPipelineInputAssemblyStateCreateInfo inputAssembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
	inputAssembly.topology = o.tcs.empty() ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST : VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
	VkPipelineTessellationStateCreateInfo tessellation = {VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO};
	tessellation.patchControlPoints = 3;
	VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
	viewport.viewportCount = viewport.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
	raster.lineWidth = 1;
	VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
	multisample.rasterizationSamples = VkSampleCountFlagBits(o.samples);
	VkPipelineColorBlendAttachmentState blendAttachment = {};
	blendAttachment.colorWriteMask = o.writeMask;
	blendAttachment.blendEnable = o.blend;
	blendAttachment.srcColorBlendFactor = blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
	vector<VkPipelineColorBlendAttachmentState> blendAttachments(o.formats.size(), blendAttachment);
	VkPipelineColorBlendStateCreateInfo blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
	blend.attachmentCount = uint32_t(o.formats.size());
	blend.pAttachments = blendAttachments.data();
	VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
	VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
	dynamic.dynamicStateCount = 2;
	dynamic.pDynamicStates = dynamicStates;
	VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
	rendering.colorAttachmentCount = uint32_t(o.formats.size());
	rendering.pColorAttachmentFormats = o.formats.data();
	VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
	info.pNext = o.renderPass ? nullptr : &rendering;
	if (o.feedback) {
		o.feedback->pNext = info.pNext;
		info.pNext = o.feedback;
	}
	info.flags = o.flags;
	info.stageCount = uint32_t(stages.size());
	info.pStages = stages.data();
	info.pVertexInputState = &vertexInput;
	info.pInputAssemblyState = &inputAssembly;
	info.pTessellationState = o.tcs.empty() ? nullptr : &tessellation;
	info.pViewportState = &viewport;
	info.pRasterizationState = &raster;
	info.pMultisampleState = &multisample;
	info.pColorBlendState = &blend;
	info.pDynamicState = &dynamic;
	info.layout = layout;
	info.renderPass = o.renderPass;
	info.subpass = o.subpass;
	*pipeline = VK_NULL_HANDLE;
	return vkCreateGraphicsPipelines(device, o.cache, 1, &info, nullptr, pipeline);
}

static uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags flags) {
	for (uint32_t i = 0; i < memoryProperties.memoryTypeCount; i++) {
		if ((bits >> i & 1) && (memoryProperties.memoryTypes[i].propertyFlags & flags) == flags) { return i; }
	}
	return 0;
}

static VkDeviceMemory allocate(const VkMemoryRequirements& req, VkMemoryPropertyFlags flags) {
	VkMemoryAllocateInfo info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	info.allocationSize = req.size;
	info.memoryTypeIndex = memoryType(req.memoryTypeBits, flags);
	VkDeviceMemory memory = VK_NULL_HANDLE;
	vkAllocateMemory(device, &info, nullptr, &memory);
	return memory;
}

static VkBuffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, void** data) {
	VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	info.size = size;
	info.usage = usage;
	VkBuffer buffer;
	vkCreateBuffer(device, &info, nullptr, &buffer);
	VkMemoryRequirements req;
	vkGetBufferMemoryRequirements(device, buffer, &req);
	VkDeviceMemory memory = allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	vkBindBufferMemory(device, buffer, memory, 0);
	vkMapMemory(device, memory, 0, size, 0, data);
	return buffer;
}

static const uint32_t size = 64;

struct Image { VkImage image; VkImageView view; };

static Image createImage(VkFormat format, uint32_t samples) {
	VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
	info.imageType = VK_IMAGE_TYPE_2D;
	info.format = format;
	info.extent = {size, size, 1};
	info.mipLevels = info.arrayLayers = 1;
	info.samples = VkSampleCountFlagBits(samples);
	info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	Image image;
	vkCreateImage(device, &info, nullptr, &image.image);
	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(device, image.image, &req);
	vkBindImageMemory(device, image.image, allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0);
	VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
	view.image = image.image;
	view.viewType = VK_IMAGE_VIEW_TYPE_2D;
	view.format = format;
	view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	vkCreateImageView(device, &view, nullptr, &image.view);
	return image;
}

static uint32_t bytesPerPixel(VkFormat format) {
	switch (format) {
		case VK_FORMAT_R32G32B32A32_SFLOAT: case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT: return 16;
		case VK_FORMAT_R32G32_SFLOAT: case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R16G16B16A16_UINT: return 8;
		default: return 4;
	}
}

enum class Draws { One, All, AllAndDispatches };

// Draws with each pipeline in turn and returns the bytes of every attachment, or of its resolve attachment.
// The clear value is 2.0 and its bits. With a render pass, the pipelines are one per subpass.
static vector<vector<uint8_t>> render(const vector<VkPipeline>& pipelines, const Options& o, Draws draws = Draws::One) {
	vector<Image> images, resolves;
	vector<VkRenderingAttachmentInfo> attachments;
	VkClearValue clear;
	for (auto& c : clear.color.float32) { c = 2; }
	for (VkFormat format : o.formats) {
		images.push_back(createImage(format, o.samples));
		resolves.push_back(o.resolve ? createImage(format, 1) : images.back());
		VkRenderingAttachmentInfo info = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
		info.imageView = images.back().view;
		info.imageLayout = info.resolveImageLayout = VK_IMAGE_LAYOUT_GENERAL;
		if (o.resolve) {
			info.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
			info.resolveImageView = resolves.back().view;
		}
		info.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		info.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		info.clearValue = clear;
		attachments.push_back(info);
	}

	static VkBuffer vertexBuffers[2], commandData;
	if ( !commandData ) {
		void* data;
		for (int b = 0; b < 2; b++) {
			vertexBuffers[b] = createBuffer(48, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &data);
			for (int i = 0; i < 12; i++) { ((float*)data)[i] = b ? 0.75f : 0.25f; }
		}
		commandData = createBuffer(256, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, &data);
		const uint32_t indices[] = {0, 1, 2}, draw[] = {3, 1, 0, 0}, drawIndexed[] = {3, 1, 0, 0, 0}, dispatch[] = {1, 1, 1};
		memcpy((char*)data, indices, sizeof(indices));
		memcpy((char*)data + 32, draw, sizeof(draw));
		memcpy((char*)data + 64, drawIndexed, sizeof(drawIndexed));
		memcpy((char*)data + 96, dispatch, sizeof(dispatch));
	}

	VkCommandBufferAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	allocInfo.commandPool = commandPool;
	allocInfo.commandBufferCount = 1;
	VkCommandBuffer cmd;
	vkAllocateCommandBuffers(device, &allocInfo, &cmd);
	VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	vkBeginCommandBuffer(cmd, &begin);
	if (draws == Draws::AllAndDispatches) {
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, VK_NULL_HANDLE);
		vkCmdDispatch(cmd, 1, 1, 1);
		vkCmdDispatchIndirect(cmd, commandData, 96);
	}
	VkRect2D area = {{0, 0}, {size, size}};
	if (o.renderPass) {
		vector<VkImageView> views;
		for (auto& image : images) { views.push_back(image.view); }
		VkFramebufferCreateInfo fb = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
		fb.renderPass = o.renderPass;
		fb.attachmentCount = uint32_t(views.size());
		fb.pAttachments = views.data();
		fb.width = fb.height = size;
		fb.layers = 1;
		VkFramebuffer framebuffer;
		vkCreateFramebuffer(device, &fb, nullptr, &framebuffer);
		vector<VkClearValue> clears(views.size(), clear);
		VkRenderPassBeginInfo info = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
		info.renderPass = o.renderPass;
		info.framebuffer = framebuffer;
		info.renderArea = area;
		info.clearValueCount = uint32_t(clears.size());
		info.pClearValues = clears.data();
		vkCmdBeginRenderPass(cmd, &info, VK_SUBPASS_CONTENTS_INLINE);
	} else {
		VkRenderingInfo info = {VK_STRUCTURE_TYPE_RENDERING_INFO};
		info.renderArea = area;
		info.layerCount = 1;
		info.colorAttachmentCount = uint32_t(attachments.size());
		info.pColorAttachments = attachments.data();
		vkCmdBeginRendering(cmd, &info);
	}
	VkViewport viewport = {0, 0, float(size), float(size), 0, 1};
	vkCmdSetViewport(cmd, 0, 1, &viewport);
	vkCmdSetScissor(cmd, 0, 1, &area);
	VkDeviceSize zero[2] = {};
	vkCmdBindVertexBuffers(cmd, 0, 2, vertexBuffers, zero);
	vkCmdBindIndexBuffer(cmd, commandData, 0, VK_INDEX_TYPE_UINT32);
	for (size_t i = 0; i < pipelines.size(); i++) {
		if (o.renderPass && i) { vkCmdNextSubpass(cmd, VK_SUBPASS_CONTENTS_INLINE); }
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[i]);
		vkCmdDraw(cmd, 3, 1, 0, 0);
		if (draws != Draws::One) {
			vkCmdDrawIndexed(cmd, 3, 1, 0, 0, 0);
			vkCmdDrawIndirect(cmd, commandData, 32, 1, 16);
			vkCmdDrawIndexedIndirect(cmd, commandData, 64, 1, 20);
		}
	}
	o.renderPass ? vkCmdEndRenderPass(cmd) : vkCmdEndRendering(cmd);

	vector<void*> data(images.size());
	if (o.samples == 1 || o.resolve) {
		for (size_t i = 0; i < images.size(); i++) {
			VkBuffer buffer = createBuffer(size * size * bytesPerPixel(o.formats[i]), VK_BUFFER_USAGE_TRANSFER_DST_BIT, &data[i]);
			VkBufferImageCopy copy = {};
			copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			copy.imageExtent = {size, size, 1};
			vkCmdCopyImageToBuffer(cmd, resolves[i].image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &copy);
		}
	}
	vkEndCommandBuffer(cmd);
	VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &cmd;
	if (vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE) || vkQueueWaitIdle(queue)) { check("submit", false); }
	vector<vector<uint8_t>> result(images.size());
	for (size_t i = 0; i < images.size(); i++) {
		if (data[i]) { result[i].assign((uint8_t*)data[i], (uint8_t*)data[i] + size * size * bytesPerPixel(o.formats[i])); }
	}
	return result;
}

#pragma mark Checks

// A pipeline that Metal rejects as it is. The reference is one that Metal accepts and that must give the same bytes.
struct Case {
	string name;
	Options options, reference;
	bool fixable = true;
	bool canRead = true;
	int retries = 1;
	vector<uint8_t> firstPixel;		// If not empty, the bytes expected in the first pixel of the first attachment
	bool valid = false;				// Metal accepts it as it is, also with the switches off
};

static const VkFormat R_F = VK_FORMAT_R32_SFLOAT, R_U = VK_FORMAT_R32_UINT, R_I = VK_FORMAT_R32_SINT, RG_F = VK_FORMAT_R32G32_SFLOAT,
	RG_U = VK_FORMAT_R32G32_UINT, RG_I = VK_FORMAT_R32G32_SINT, RGBA_F = VK_FORMAT_R32G32B32A32_SFLOAT, RGBA_U = VK_FORMAT_R32G32B32A32_UINT,
	RGBA_I = VK_FORMAT_R32G32B32A32_SINT, RGBA8 = VK_FORMAT_R8G8B8A8_UNORM, RGBA8_U = VK_FORMAT_R8G8B8A8_UINT, RGBA8_I = VK_FORMAT_R8G8B8A8_SINT,
	RG16_U = VK_FORMAT_R16G16_UINT, RGBA16_U = VK_FORMAT_R16G16B16A16_UINT, RG16_F = VK_FORMAT_R16G16_SFLOAT, RGBA8_S = VK_FORMAT_R8G8B8A8_SNORM;

static string plainVS, colorVS, missingAttributeVS, missingAttributesVS, readAttributeVS, colorFS, missingInputFS;
static string tcs, tes;

static void initShaders() {
	plainVS = vertex("", "", "", "");
	colorVS = vertex("%o", outDecoration, "%o = OpVariable %of4 Output\n", "OpStore %o %half\n");
	readAttributeVS = vertex("%a %o", "OpDecorate %a Location 0\n" + outDecoration, "%a = OpVariable %if4 Input\n%o = OpVariable %of4 Output\n",
		"%av = OpLoad %f4 %a\nOpStore %o %av\n");
	missingAttributeVS = vertex("%a %m %o", "OpDecorate %a Location 0\nOpDecorate %m Location 3\n" + outDecoration,
		"%a = OpVariable %if4 Input\n%m = OpVariable %if4 Input\n%o = OpVariable %of4 Output\n",
		"%av = OpLoad %f4 %a\n%mv = OpLoad %f4 %m\n%sum = OpFAdd %f4 %av %mv\nOpStore %o %sum\n");
	missingAttributesVS = vertex("%a %m %n %o", "OpDecorate %a Location 0\nOpDecorate %m Location 3\nOpDecorate %n Location 4\n" + outDecoration,
		"%a = OpVariable %if4 Input\n%m = OpVariable %iu4 Input\n%n = OpVariable %ii4 Input\n%o = OpVariable %of4 Output\n",
		"%av = OpLoad %f4 %a\n%mv = OpLoad %u4 %m\n%mf = OpConvertUToF %f4 %mv\n%nv = OpLoad %i4 %n\n%nf = OpConvertSToF %f4 %nv\n"
		"%s1 = OpFAdd %f4 %av %mf\n%s2 = OpFAdd %f4 %s1 %nf\nOpStore %o %s2\n");
	colorFS = fragment('f', "%in %o", "OpDecorate %in Location 0\n" + outDecoration, "%in = OpVariable %if4 Input\n" + outVariable,
		"%iv = OpLoad %f4 %in\nOpStore %o %iv\n");
	missingInputFS = fragment('f', "%in %m %mu %mc %o", "OpDecorate %in Location 0\nOpDecorate %m Location 10\nOpDecorate %mu Location 11\nOpDecorate %mu Flat\n"
		"OpDecorate %mc Location 12\nOpDecorate %mc Component 2\n" + outDecoration,
		"%in = OpVariable %if4 Input\n%m = OpVariable %if4 Input\n%mu = OpVariable %iu2 Input\n%mc = OpVariable %if Input\n" + outVariable,
		"%iv = OpLoad %f4 %in\n%mv = OpLoad %f4 %m\n%uv = OpLoad %u2 %mu\n%ux = OpCompositeExtract %u %uv 0\n%uf = OpConvertUToF %f %ux\n"
		"%cv = OpLoad %f %mc\n%s = OpFAdd %f %uf %cv\n%sv = OpCompositeConstruct %f4 %s %s %s %s\n%t1 = OpFAdd %f4 %iv %mv\n%t2 = OpFAdd %f4 %t1 %sv\nOpStore %o %t2\n");
	tcs = "OpCapability Tessellation\nOpMemoryModel Logical GLSL450\nOpEntryPoint TessControl %main \"main\" %id %in %out %outer %inner\n"
		"OpExecutionMode %main OutputVertices 3\nOpDecorate %id BuiltIn InvocationId\nOpDecorate %outer BuiltIn TessLevelOuter\nOpDecorate %outer Patch\n"
		"OpDecorate %inner BuiltIn TessLevelInner\nOpDecorate %inner Patch\nOpMemberDecorate %pv 0 BuiltIn Position\nOpDecorate %pv Block\n" + types + R"(
		%pv = OpTypeStruct %f4
		%n32 = OpConstant %u 32
		%ain = OpTypeArray %pv %n32
		%aout = OpTypeArray %pv %u_3
		%pin = OpTypePointer Input %ain
		%pout = OpTypePointer Output %aout
		%a4 = OpTypeArray %f %u_4
		%a2 = OpTypeArray %f %u_2
		%pa4 = OpTypePointer Output %a4
		%pa2 = OpTypePointer Output %a2
		%id = OpVariable %ii Input
		%in = OpVariable %pin Input
		%out = OpVariable %pout Output
		%outer = OpVariable %pa4 Output
		%inner = OpVariable %pa2 Output
		%main = OpFunction %void None %fn
		%start = OpLabel
		%iv = OpLoad %i %id
		%pi = OpAccessChain %if4 %in %iv %u_0
		%v = OpLoad %f4 %pi
		%po = OpAccessChain %of4 %out %iv %u_0
		OpStore %po %v
		%o0 = OpAccessChain %of %outer %u_0
		OpStore %o0 %f_1
		%o1 = OpAccessChain %of %outer %u_1
		OpStore %o1 %f_1
		%o2 = OpAccessChain %of %outer %u_2
		OpStore %o2 %f_1
		%i0 = OpAccessChain %of %inner %u_0
		OpStore %i0 %f_1
		OpReturn
		OpFunctionEnd
		)";
	tes = "OpCapability Tessellation\nOpMemoryModel Logical GLSL450\nOpEntryPoint TessEval %main \"main\" %coord %pos\n"
		"OpExecutionMode %main Triangles\nOpExecutionMode %main SpacingEqual\nOpExecutionMode %main VertexOrderCcw\n"
		"OpDecorate %coord BuiltIn TessCoord\nOpDecorate %pos BuiltIn Position\n" + types + R"(
		%coord = OpVariable %if3 Input
		%pos = OpVariable %of4 Output
		%main = OpFunction %void None %fn
		%start = OpLabel
		%c = OpLoad %f3 %coord
		%x = OpCompositeExtract %f %c 0
		%y = OpCompositeExtract %f %c 1
		%p = OpCompositeConstruct %f4 %x %y %f_h %f_1
		OpStore %pos %p
		OpReturn
		OpFunctionEnd
		)";
}

static VkRenderPass createRenderPass(VkFormat first) {
	VkAttachmentDescription attachments[2] = {};
	for (auto& a : attachments) {
		a.format = RGBA8;
		a.samples = VK_SAMPLE_COUNT_1_BIT;
		a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		a.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
	}
	attachments[0].format = first;
	VkAttachmentReference refs[2] = {{0, VK_IMAGE_LAYOUT_GENERAL}, {1, VK_IMAGE_LAYOUT_GENERAL}};
	VkSubpassDescription subpasses[2] = {};
	for (int i = 0; i < 2; i++) {
		subpasses[i].colorAttachmentCount = 1;
		subpasses[i].pColorAttachments = &refs[i];
	}
	VkSubpassDependency dependency = {0, 1, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0};
	VkRenderPassCreateInfo info = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
	info.attachmentCount = info.subpassCount = 2;
	info.pAttachments = attachments;
	info.pSubpasses = subpasses;
	info.dependencyCount = 1;
	info.pDependencies = &dependency;
	VkRenderPass renderPass;
	vkCreateRenderPass(device, &info, nullptr, &renderPass);
	return renderPass;
}

// 0113 reads a vertex buffer for undescribed attributes only with this variable set to a nonzero number, as MoltenVK reads it.
static bool attributesFromBuffer() {
	const char* value = getenv("MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER");
	return value && atoi(value) != 0;
}

static vector<Case> cases() {
	vector<Case> result;
	auto add = [&](const string& name, const string& fs, vector<VkFormat> formats, vector<VkFormat> referenceFormats, const string& referenceFS = "") -> Case& {
		Case c;
		c.name = name;
		c.options.vs = c.reference.vs = plainVS;
		c.options.fs = fs;
		c.reference.fs = referenceFS.empty() ? fs : referenceFS;
		c.options.formats = formats;
		c.reference.formats = referenceFormats;
		result.push_back(c);
		return result.back();
	};
	auto reject = [&](const string& name, const string& fs, vector<VkFormat> formats, int retries = 0) -> Case& {
		Case& c = add(name, fs, formats, {});
		c.fixable = false;
		c.retries = retries;
		return c;
	};

	// Color output types (0204)
	add("output f4 to R32_UINT", store('f'), {R_U}, {R_F});
	add("output f4 to R32_SINT", store('f'), {R_I}, {R_F});
	add("output f4 to RG32_UINT", store('f'), {RG_U}, {RG_F});
	add("output f4 to RGBA32_UINT", store('f'), {RGBA_U}, {RGBA_F});
	add("output f4 to RGBA32_SINT", store('f'), {RGBA_I}, {RGBA_F});
	add("output u4 to R32_SFLOAT", store('u'), {R_F}, {R_U});
	add("output u4 to RGBA32_SFLOAT", store('u'), {RGBA_F}, {RGBA_U});
	add("output i4 to RG32_SFLOAT", store('i'), {RG_F}, {RG_I});
	add("output i4 to R32_UINT", store('i'), {R_U}, {R_I});
	add("output u4 to RGBA32_SINT", store('u'), {RGBA_I}, {RGBA_U});
	add("output f to R32_UINT", fragment('f', "%o", outDecoration, "%o = OpVariable %o$K Output\n", "OpStore %o $1\n"), {R_U}, {R_F});

	const string scalarZero = "%$K_zero = OpConstantNull %$K\n%zero = OpConstantNull %$K4\n";
	const string components =
		"%p0 = OpAccessChain %o$K %o %u_0\nOpStore %p0 $4\n%p1 = OpAccessChain %o$K %o %u_1\nOpStore %p1 $3\n"
		"%p2 = OpAccessChain %o$K %o %u_2\nOpStore %p2 $2\n%p3 = OpAccessChain %o$K %o %u_3\nOpStore %p3 $1\n";
	add("write components", fragment('f', "%o", outDecoration, outVariable, components), {RGBA_U}, {RGBA_F});
	add("write components, u4 to f4", fragment('u', "%o", outDecoration, outVariable, components), {RGBA_F}, {RGBA_U});
	const string whenLeft = "OpSelectionMerge %end 0\nOpBranchConditional %left %then %end\n%then = OpLabel\n";
	const string end = "OpBranch %end\n%end = OpLabel\n";
	add("conditional write", fragment('f', "%o", outDecoration, outVariable + scalarZero, "OpStore %o %zero\n" + whenLeft + "OpStore %o $V\n" + end), {RGBA_U}, {RGBA_F});
	add("conditional write of one component", fragment('f', "%o", outDecoration, outVariable + scalarZero,
		"OpStore %o $V\n" + whenLeft + "%p1 = OpAccessChain %o$K %o %u_1\nOpStore %p1 %$K_zero\n" + end), {RGBA_U}, {RGBA_F});
	add("early return", fragment('f', "%o", outDecoration, outVariable + scalarZero,
		"OpStore %o $V\n" + whenLeft + "OpReturn\n%end = OpLabel\nOpStore %o %zero\n"), {RG_I}, {RG_F});
	add("discard", fragment('f', "%o", outDecoration, outVariable, "OpStore %o $V\n" + whenLeft + "OpKill\n%end = OpLabel\n"), {R_U}, {R_F});
	add("read back", fragment('f', "%o", outDecoration, outVariable + scalarZero,
		"OpStore %o $V\n%r = OpLoad %$K4 %o\n%r1 = OpCompositeExtract %$K %r 1\n%p3 = OpAccessChain %o$K %o %u_3\n%r3 = OpLoad %$K %p3\n"
		"%n = OpSelect %$K %left %r1 %r3\n%p0 = OpAccessChain %o$K %o %u_0\nOpStore %p0 %n\n"), {RGBA_U}, {RGBA_F});
	add("relaxed precision", fragment('f', "%o", outDecoration + "OpDecorate %o RelaxedPrecision\n", outVariable, "OpStore %o $V\n"), {RGBA_U}, {RGBA_F});
	add("output component 1", fragment('f', "%o", outDecoration + "OpDecorate %o Component 1\n", "%o = OpVariable %o$K Output\n", "OpStore %o $1\n"), {RG_U}, {RG_F}).canRead = false;

	add("second entry point with the same output", fragment('f', "%o\nOpEntryPoint Fragment %other \"other\" %coord %o\nOpExecutionMode %other OriginUpperLeft", outDecoration,
		outVariable, "OpStore %o $V\nOpReturn\nOpFunctionEnd\n%other = OpFunction %void None %fn\n%otherStart = OpLabel\nOpStore %o %half\n"), {R_U}, {R_F});
	const string two = outDecoration + "OpDecorate %q Location 1\n", twoVariables = outVariable + "%q = OpVariable %of4 Output\n";
	add("two attachments, one matches", fragment('f', "%o %q", two, twoVariables, "OpStore %o $V\nOpStore %q %half\n"), {R_U, RGBA8}, {R_F, RGBA8});
	add("two attachments, none matches", fragment('u', "%o %q", two, twoVariables, "OpStore %o $V\nOpStore %q %vf\n"), {RGBA_F, RG_I}, {RGBA_U, RG_F});
	add("sample mask output", fragment('f', "%o %mask", outDecoration + "OpDecorate %mask BuiltIn SampleMask\n",
		outVariable + "%ma = OpTypeArray %i %u_1\n%pma = OpTypePointer Output %ma\n%mask = OpVariable %pma Output\n",
		"OpStore %o $V\n%mp = OpAccessChain %oi %mask %u_0\n%mi = OpSelect %i %left %i_1 %i_2\nOpStore %mp %mi\n"), {R_U}, {R_F});
	{
		Case& c = add("4 samples", store('f'), {R_U}, {R_F});
		c.options.samples = c.reference.samples = 4;
		c.canRead = false;
	}
	{
		Case& c = add("4 samples, resolved", store('u'), {R_F}, {R_F}, store('f'));
		c.options.samples = c.reference.samples = 4;
		c.options.resolve = c.reference.resolve = true;
	}
	{
		Case& c = add("blending", store('u'), {R_F}, {R_F}, store('f'));
		c.options.blend = c.reference.blend = true;
	}
	{
		Case& c = add("write mask 0", store('f'), {R_U}, {R_F});
		c.options.writeMask = c.reference.writeMask = 0;
	}
	{
		Case& c = add("write mask of one component", store('f'), {RGBA_U}, {RGBA_F});
		c.options.writeMask = c.reference.writeMask = 2;
	}
	{
		Case& c = add("tessellation", store('f'), {R_U}, {R_F});
		c.options.tcs = c.reference.tcs = tcs;
		c.options.tes = c.reference.tes = tes;
	}
	// A float and a uint at one location, at component 0 and 1 or swapped. Metal accepts the other combinations as they are.
	for (auto [format, swapped] : {std::make_pair(RG_F, false), {RG_I, false}, {RG_I, true}, {RG_U, true}}) {
		string fs = fragment('f', "%o %q", outDecoration + "OpDecorate %q Location 0\nOpDecorate %" + (swapped ? "o" : "q") + " Component 1\n",
			"%o = OpVariable %of Output\n%q = OpVariable %ou Output\n", "OpStore %o $1\nOpStore %q %b2\n");
		string reference = fragment('u', "%o", outDecoration, "%o = OpVariable %ou4 Output\n",
			string("%v = OpCompositeConstruct %u4 ") + (swapped ? "%b2 %b1" : "%b1 %b2") + " %u_0 %u_0\nOpStore %o %v\n");
		add("two types at one location, format " + std::to_string(format) + (swapped ? ", swapped" : ""), fs, {format}, {RG_U}, reference);
	}
	// 8- and 16-bit integer attachments get each 32-bit component clamped to their range, as for an integer output of the
	// same bits. In the first pixel these are 0x12345, 0xfffedcba, 0x5a5b791f and 0xa5a486e0, out of range for all of them.
	// Normalized and 16-bit float attachments are float.
	add("output f4 to RGBA8_UINT", store('f'), {RGBA8_U}, {RGBA8_U}, store('u')).firstPixel = {0xff, 0xff, 0xff, 0xff};
	add("output f4 to RGBA8_SINT", store('f'), {RGBA8_I}, {RGBA8_I}, store('i')).firstPixel = {0x7f, 0x80, 0x7f, 0x80};
	add("output f4 to RG16_UINT", store('f'), {RG16_U}, {RG16_U}, store('u')).firstPixel = {0xff, 0xff, 0xff, 0xff};
	add("output i4 to RGBA16_UINT", store('i'), {RGBA16_U}, {RGBA16_U}, store('u')).firstPixel = vector<uint8_t>(8, 0xff);
	add("output u4 to RGBA8_UNORM", store('u'), {RGBA8}, {RGBA8}, store('f'));
	add("output i4 to RGBA8_SNORM", store('i'), {RGBA8_S}, {RGBA8_S}, store('f'));
	add("output u4 to RG16_SFLOAT", store('u'), {RG16_F}, {RG16_F}, store('f'));
	add("two attachments, 32 and 8 bits", fragment('f', "%o %q", two, twoVariables, "OpStore %o $V\nOpStore %q %vf\n"), {R_U, RGBA8_U}, {R_U, RGBA8_U},
		fragment('u', "%o %q", two, outVariable + "%q = OpVariable %ou4 Output\n", "OpStore %o $V\nOpStore %q %bits\n"));
	reject("at most one retry", fragment('f', "%o %a", outDecoration + "OpDecorate %a Location 1\n",
		outVariable + "%ar = OpTypeArray %f4 %u_2\n%pa = OpTypePointer Output %ar\n%a = OpVariable %pa Output\n",
		"OpStore %o $V\n%p0 = OpAccessChain %of4 %a %u_0\nOpStore %p0 $V\n%p1 = OpAccessChain %of4 %a %u_1\nOpStore %p1 $V\n"), {R_U, R_U, R_U}, 1);
	reject("initialized output", fragment('f', "%o", outDecoration, "%zero = OpConstantNull %f4\n%o = OpVariable %of4 Output %zero\n", "OpStore %o $V\n"), {R_U});
	reject("output array", fragment('f', "%o", outDecoration, "%a = OpTypeArray %f4 %u_2\n%pa = OpTypePointer Output %a\n%o = OpVariable %pa Output\n",
		"%p0 = OpAccessChain %of4 %o %u_0\nOpStore %p0 $V\n%p1 = OpAccessChain %of4 %o %u_1\nOpStore %p1 $V\n"), {R_U, R_U});
	reject("output written by a copy", fragment('f', "%o", outDecoration, outVariable + "%pf = OpTypePointer Private %f4\n%tmp = OpVariable %pf Private\n",
		"OpStore %tmp $V\nOpCopyMemory %o %tmp\n"), {R_U});
	reject("dual source", fragment('f', "%o %q", outDecoration + "OpDecorate %q Location 0\nOpDecorate %q Index 1\n", twoVariables, "OpStore %o $V\nOpStore %q %half\n"), {R_U});

	// Vertex attributes (0110) and vertex outputs (0112)
	// The bytes 00 00 80 3e of 0.25, as unsigned or signed bytes, which the same shader reads where the pipeline describes them so.
	// That is 0113, only with MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=1. Without it the attributes read the zeros of 0110,
	// so the reference is a shader that does not read them.
	const bool fromBuffer = attributesFromBuffer();
	auto zeros = [&](Case& c, const string& vs) {
		if ( !fromBuffer ) {
			c.reference.vs = vs;
			c.reference.moreAttributes = c.options.moreAttributes;
		}
	};
	{
		Case& c = add("missing vertex attribute", colorFS, {RGBA_F}, {RGBA_F});
		c.options.vs = c.reference.vs = missingAttributeVS;
		c.options.attribute = c.reference.attribute = true;
		c.reference.moreAttributes = {{3, 0, VK_FORMAT_R8G8B8A8_USCALED, 0}};
		zeros(c, readAttributeVS);
		c.retries = 0;
	}
	{
		Case& c = add("missing integer vertex attributes", colorFS, {RGBA_F}, {RGBA_F});
		c.options.vs = c.reference.vs = missingAttributesVS;
		c.options.attribute = c.reference.attribute = true;
		c.reference.moreAttributes = {{3, 0, VK_FORMAT_R8G8B8A8_UINT, 0}, {4, 0, VK_FORMAT_R8G8B8A8_SINT, 0}};
		zeros(c, readAttributeVS);
		c.retries = 0;
	}
	// Binding 1 has the lower Metal index; its 0.75 has the bytes 00 00 40 3f. A buffer counts only with 4 bytes at offset 0.
	const string twoBufferVS = vertex("%a %b %m %o", "OpDecorate %a Location 0\nOpDecorate %b Location 1\nOpDecorate %m Location 3\n" + outDecoration,
		"%a = OpVariable %if4 Input\n%b = OpVariable %if4 Input\n%m = OpVariable %if4 Input\n%o = OpVariable %of4 Output\n",
		"%av = OpLoad %f4 %a\n%bv = OpLoad %f4 %b\n%mv = OpLoad %f4 %m\n%s1 = OpFAdd %f4 %av %bv\n%s2 = OpFAdd %f4 %s1 %mv\nOpStore %o %s2\n");
	const string twoBufferReadVS = vertex("%a %b %o", "OpDecorate %a Location 0\nOpDecorate %b Location 1\n" + outDecoration,
		"%a = OpVariable %if4 Input\n%b = OpVariable %if4 Input\n%o = OpVariable %of4 Output\n",
		"%av = OpLoad %f4 %a\n%bv = OpLoad %f4 %b\n%s1 = OpFAdd %f4 %av %bv\nOpStore %o %s1\n");
	for (VkFormat second : {VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R8G8_UNORM}) {
		bool full = second == VK_FORMAT_R32G32B32A32_SFLOAT;
		Case& c = add(string("missing vertex attribute, two vertex buffers, the second with ") + (full ? "4 bytes" : "2 bytes") + " at offset 0", colorFS, {RGBA_F}, {RGBA_F});
		c.options.vs = c.reference.vs = twoBufferVS;
		c.options.attribute = c.reference.attribute = true;
		c.options.bindings = c.reference.bindings = 2;
		c.options.moreAttributes = {{1, 1, second, 0}};
		c.reference.moreAttributes = {{1, 1, second, 0}, {3, full ? 1u : 0u, VK_FORMAT_R8G8B8A8_USCALED, 0}};
		zeros(c, twoBufferReadVS);
		c.retries = 0;
	}
	{
		// Only a 2-byte attribute at offset 0, with stride 16: the last vertex may hold no more, so the attribute reads zero.
		Case& c = add("missing vertex attribute, no 4 bytes at offset 0", colorFS, {RGBA_F}, {RGBA_F});
		c.options.vs = missingAttributeVS;
		c.reference.vs = readAttributeVS;
		c.options.attribute = c.reference.attribute = true;
		c.options.attributeFormat = c.reference.attributeFormat = VK_FORMAT_R16_SFLOAT;
		c.retries = 0;
	}
	{
		// Stride 0 with a 2-byte attribute gives a Metal stride of 2, which 4 bytes would pass, so the attribute reads zero.
		Case& c = add("missing vertex attribute, vertex buffer stride below 4", colorFS, {RGBA_F}, {RGBA_F});
		c.options.vs = missingAttributeVS;
		c.reference.vs = readAttributeVS;
		c.options.attribute = c.reference.attribute = true;
		c.options.attributeFormat = c.reference.attributeFormat = VK_FORMAT_R16_SFLOAT;
		c.options.stride = c.reference.stride = 0;
		c.retries = 0;
	}
	{
		Case& c = add("no vertex input state", colorFS, {RGBA8}, {RGBA8});
		c.options.vs = missingAttributeVS;
		c.reference.vs = vertex("%o", outDecoration, "%zero = OpConstantNull %f4\n%o = OpVariable %of4 Output\n", "OpStore %o %zero\n");
		c.retries = 0;
	}
	{
		Case& c = add("missing vertex outputs", missingInputFS, {RGBA8}, {RGBA8}, colorFS);
		c.options.vs = c.reference.vs = colorVS;
	}
	{
		Case& c = add("all three", missingInputFS, {R_U}, {R_F}, colorFS);
		c.options.vs = c.reference.vs = missingAttributeVS;
		c.options.attribute = c.reference.attribute = true;
		c.reference.moreAttributes = {{3, 0, VK_FORMAT_R8G8B8A8_USCALED, 0}};
		zeros(c, readAttributeVS);
		c.retries = 2;
	}
	// The fragment shader reads location 0 as uint4, which the vertex shader writes as the float4 0.5, 0.5, 0.5, 1.
	const string uintInput = "OpDecorate %in Location 0\nOpDecorate %in Flat\n", readUint = "%iv = OpLoad %u4 %in\n%fv = OpConvertUToF %f4 %iv\n";
	const string uintColorVS = vertex("%o", outDecoration, "%o = OpVariable %ou4 Output\n", "%hu = OpBitcast %u4 %half\nOpStore %o %hu\n");
	{
		Case& c = add("vertex output with another type", fragment('f', "%in %o", uintInput + outDecoration, "%in = OpVariable %iu4 Input\n" + outVariable,
			readUint + "OpStore %o %fv\n"), {RGBA_F}, {RGBA_F});
		c.options.vs = colorVS;
		c.reference.vs = uintColorVS;
	}
	{
		Case& c = add("vertex output with another type, and a missing one", fragment('f', "%in %m %o", uintInput + "OpDecorate %m Location 10\n" + outDecoration,
			"%in = OpVariable %iu4 Input\n%m = OpVariable %if4 Input\n" + outVariable, readUint + "%mv = OpLoad %f4 %m\n%s = OpFAdd %f4 %fv %mv\nOpStore %o %s\n"),
			{RGBA_F}, {RGBA_F});
		c.options.vs = colorVS;
		c.reference.vs = vertex("%o %z", outDecoration + "OpDecorate %z Location 10\n", "%o = OpVariable %ou4 Output\n%zero = OpConstantNull %f4\n%z = OpVariable %of4 Output %zero\n",
			"%hu = OpBitcast %u4 %half\nOpStore %o %hu\n");
	}
	// Metal accepts signed against unsigned, so 0114 leaves them, and 0112 alone repairs the missing location, as before.
	const string intInput = "%iv = OpLoad %i4 %in\n%fv = OpConvertSToF %f4 %iv\n";
	{
		Case& c = add("uint vertex output to an int input, accepted as it is", fragment('f', "%in %o", uintInput + outDecoration,
			"%in = OpVariable %ii4 Input\n" + outVariable, intInput + "OpStore %o %fv\n"), {RGBA_F}, {RGBA_F});
		c.options.vs = c.reference.vs = uintColorVS;
		c.retries = 0;
		c.valid = true;
	}
	{
		Case& c = add("uint vertex output to an int input, and a missing one", fragment('f', "%in %m %o", uintInput + "OpDecorate %m Location 10\n" + outDecoration,
			"%in = OpVariable %ii4 Input\n%m = OpVariable %if4 Input\n" + outVariable, intInput + "%mv = OpLoad %f4 %m\n%s = OpFAdd %f4 %fv %mv\nOpStore %o %s\n"),
			{RGBA_F}, {RGBA_F});
		c.options.vs = uintColorVS;
		c.reference.vs = vertex("%o %z", outDecoration + "OpDecorate %z Location 10\n", "%o = OpVariable %ou4 Output\n%zero = OpConstantNull %f4\n%z = OpVariable %of4 Output %zero\n",
			"%hu = OpBitcast %u4 %half\nOpStore %o %hu\n");
	}
	{
		Case& c = reject("vertex output with another type and vector length", fragment('f', "%in %o", uintInput + outDecoration, "%in = OpVariable %iu2 Input\n" + outVariable,
			"%iv = OpLoad %u2 %in\n%ix = OpCompositeExtract %u %iv 0\n%fx = OpConvertUToF %f %ix\n%fv = OpCompositeConstruct %f4 %fx %fx %fx %fx\nOpStore %o %fv\n"), {RGBA8});
		c.options.vs = colorVS;
	}
	return result;
}

static VkResult create(const Options& o, VkPipeline* pipeline, int* retryCount) {
	int before = retries;
	VkResult result = createPipeline(o, pipeline);
	*retryCount = retries - before;
	return result;
}

static void checkCase(const Case& c, bool off) {
	VkPipeline pipeline, reference;
	int n, refN;
	VkResult result = create(c.options, &pipeline, &n);
	if (off && c.valid) {
		check(c.name + ": created with the switch off", result == VK_SUCCESS && pipeline && n == 0);
		return;
	}
	if (off || !c.fixable) {
		check(c.name + (off ? ": fails with the switch off" : ": fails as in the base"), result != VK_SUCCESS && !pipeline && n == (off ? 0 : c.retries));
		return;
	}
	if (result || !pipeline || n != c.retries) {
		printf("      result %d, %d retries\n", result, n);
		check(c.name + ": created", false);
		return;
	}
	if (create(c.reference, &reference, &refN) || refN) {
		check(c.name + ": reference", false);
		return;
	}
	auto got = render({pipeline}, c.options), want = render({reference}, c.reference);
	check(c.name, !c.canRead || got == want);
	if ( !c.firstPixel.empty() ) {
		vector<uint8_t> first(got[0].begin(), got[0].begin() + std::min(got[0].size(), c.firstPixel.size()));
		printf("      first pixel:");
		for (uint8_t b : first) { printf(" %02x", b); }
		printf("\n");
		check(c.name + ": the bytes of the first pixel", first == c.firstPixel);
	}
	if (c.canRead && got != want) {
		for (size_t i = 0; i < got.size(); i++) {
			for (size_t b = 0, shown = 0; b + 4 <= got[i].size() && shown < 4; b += 4) {
				uint32_t g, w;
				memcpy(&g, &got[i][b], 4);
				memcpy(&w, &want[i][b], 4);
				if (g != w) { printf("      attachment %zu, byte %zu: %08x, expected %08x\n", i, b, g, w); shown++; }
			}
		}
	}
}

static void checkSubpasses() {
	vector<vector<uint8_t>> results[2];
	for (int reference = 0; reference < 2; reference++) {
		Options o;
		o.vs = colorVS;
		o.fs = store('f');
		o.formats = {reference ? R_F : R_U, RGBA8};
		o.renderPass = createRenderPass(o.formats[0]);
		Options o0 = o, o1 = o;
		o0.formats.resize(1);
		o1.formats.resize(1);
		o1.fs = colorFS;
		o1.subpass = 1;
		VkPipeline p0, p1;
		if (createPipeline(o0, &p0) || createPipeline(o1, &p1)) {
			check("two subpasses: created", false);
			return;
		}
		results[reference] = render({p0, p1}, o);
	}
	check("two subpasses", results[0] == results[1]);
}

static vector<uint8_t> cacheData(VkPipelineCache cache) {
	size_t n = 0;
	vkGetPipelineCacheData(device, cache, &n, nullptr);
	vector<uint8_t> data(n);
	vkGetPipelineCacheData(device, cache, &n, data.data());
	return data;
}

static VkPipelineCache createCache(const vector<uint8_t>& data = {}) {
	VkPipelineCacheCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
	info.initialDataSize = data.size();
	info.pInitialData = data.data();
	VkPipelineCache cache = VK_NULL_HANDLE;
	vkCreatePipelineCache(device, &info, nullptr, &cache);
	return cache;
}

// The MSL shaders in cache data that is not compressed.
static std::set<string> shadersIn(const vector<uint8_t>& data) {
	static const string start = "#include <metal_stdlib>";
	std::set<string> result;
	string text(data.begin(), data.end());
	for (size_t at = text.find(start); at != string::npos; at = text.find(start, at + 1)) {
		size_t end = at;
		while (end < text.size() && (isprint((unsigned char)text[end]) || isspace((unsigned char)text[end]))) { end++; }
		string shader = text.substr(at, end - at);
		result.insert(shader.substr(0, shader.rfind('}') + 1));
	}
	return result;
}

// Pipelines that share shader modules: the valid ones use the original shaders of those that are corrected.
static vector<Case> cacheCases() {
	vector<Case> result;
	for (auto& c : cases()) {
		if (c.name == "output f4 to R32_UINT" || c.name == "missing vertex attribute" || c.name == "missing vertex outputs" || c.name == "all three") { result.push_back(c); }
	}
	return result;
}

// Pipelines whose fragment shaders differ only in a constant, so that each has a shader library of its own.
static vector<Options> distinctPipelines() {
	vector<Options> result;
	for (int i = 0; i < 48; i++) {
		Options o;
		o.vs = plainVS;
		o.fs = fragment('f', "%o", outDecoration, outVariable + "%k = OpConstant %f " + std::to_string(i + 1) + ".25\n%kv = OpConstantComposite %f4 %k %k %k %k\n",
			"%sum = OpFAdd %f4 %vf %kv\nOpStore %o %sum\n");
		o.formats = {RGBA_F};
		result.push_back(o);
	}
	return result;
}

static vector<uint8_t> readFile(const string& path) {
	vector<uint8_t> data;
	if (FILE* file = fopen(path.c_str(), "rb")) {
		for (int c; (c = fgetc(file)) != EOF; ) { data.push_back(uint8_t(c)); }
		fclose(file);
	}
	return data;
}

static bool writeFile(const string& path, const vector<uint8_t>& data) {
	FILE* file = fopen(path.c_str(), "wb");
	bool written = file && fwrite(data.data(), 1, data.size(), file) == data.size();
	if (file) { fclose(file); }
	return written;
}

static void checkCacheWrite(const char* path) {
	const char* algorithm = getenv("MVK_CONFIG_SHADER_COMPRESSION_ALGORITHM");
	bool compressed = !algorithm || atoi(algorithm) != 0;

	// The shaders of valid pipelines, alone.
	VkPipelineCache validCache = createCache(), cache = createCache();
	std::map<string, VkShaderModule> modules;
	VkPipeline pipeline;
	for (auto c : cacheCases()) {
		c.reference.cache = validCache;
		createPipeline(c.reference, &pipeline);
	}
	// The same pipelines, after corrected ones that use the same modules and the same cache.
	for (auto c : cacheCases()) {
		c.options.cache = c.reference.cache = cache;
		c.options.modules = c.reference.modules = &modules;
		checkCase(c, false);
	}
	for (auto o : distinctPipelines()) {
		o.cache = cache;
		createPipeline(o, &pipeline);
	}
	auto validData = cacheData(validCache), data = cacheData(cache);
	auto valid = shadersIn(validData), all = shadersIn(data);
	if (compressed) {
		string text(data.begin(), data.end());
		check("cache data holds LZ4", text.find("bv41") != string::npos);
	} else {
		check("cache data is not compressed, and holds the shaders of the valid pipelines unchanged and more",
			  !valid.empty() && all.size() > valid.size() && std::includes(all.begin(), all.end(), valid.begin(), valid.end()));
	}
	check("cache written", writeFile(path, data));
}

static void checkCacheRead(const vector<uint8_t>& data) {
	VkPipelineCache cache = createCache(data);
	VkPipeline pipeline;
	uint32_t converted = conversions();
	for (auto c : cacheCases()) {
		// Stored shaders compile on first use, so FAIL_ON_PIPELINE_COMPILE_REQUIRED would fail here; a shader that is
		// not in the cache is converted, which the check below catches.
		c.options.cache = c.reference.cache = cache;
		c.name += ", from the cache";
		checkCase(c, false);
	}
	check("no shader converted, all came from the cache", conversions() == converted);
	check("cache data has the same size", cacheData(cache).size() == data.size());
	Options other;
	other.vs = colorVS;
	other.fs = store('u');
	other.formats = {R_U};
	other.cache = cache;
	other.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
	check("a shader that is not in the cache is not found", createPipeline(other, &pipeline) == VK_PIPELINE_COMPILE_REQUIRED);
}

// 0206: the first word of pipelineCacheUUID is 0x5BA049B7, written big-endian as 1.4.2-patched.3 wrote its Git
// revision, whatever the Git revision of this build. Cache data with that word is read and used; data with another
// word, or another OS and GPU word, is ignored. Its UUID sits after four 32-bit header fields.
static void checkCacheIdentity(const char* path) {
	VkPhysicalDeviceProperties props;
	vkGetPhysicalDeviceProperties(physicalDevice, &props);
	const uint8_t* u = props.pipelineCacheUUID;
	printf("      pipelineCacheUUID %02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n",
		   u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
	static const uint8_t id[] = {0x5B, 0xA0, 0x49, 0xB7};
	check("the first word of pipelineCacheUUID is the fixed identifier 5BA049B7", memcmp(u, id, 4) == 0);

	const size_t at = 16, emptySize = 16 + VK_UUID_SIZE + 4;	// header, then the EOF entry type
	vector<uint8_t> data = readFile(path);
	if (data.size() <= emptySize) { check("cache data to read", false); return; }
	memcpy(&data[at], id, 4);	// The header of 1.4.2-patched.3; data written by this build already has it.
	auto ignored = [&](size_t offset, const vector<uint8_t>& bytes) {
		vector<uint8_t> other = data;
		std::copy(bytes.begin(), bytes.end(), other.begin() + at + offset);
		return cacheData(createCache(other)).size() == emptySize;
	};
	check("data with the first word A9E8A851 of 1.4.2-patched.4 is ignored", ignored(0, {0xA9, 0xE8, 0xA8, 0x51}));
	check("data with another OS and GPU word is ignored", ignored(4, {uint8_t(u[4] ^ 1)}) && ignored(7, {uint8_t(u[7] ^ 1)}));
	checkCacheRead(data);
}

// Stored shaders compile on first use, once. Writes the data of a cache read and not used, and of a cache that such a
// cache was merged into, to <path>.saved and <path>.merged, for "read" in another process.
static void checkDeferredCompile(const char* path) {
	vector<uint8_t> data = readFile(path);
	Options o = cacheCases()[0].reference;
	std::map<string, VkShaderModule> modules;
	modules[o.vs] = shader(o.vs);
	modules[o.fs] = shader(o.fs);
	o.modules = &modules;
	VkPipeline pipeline, uncached;
	createPipeline(o, &uncached);

	// Creation feedback for the pipeline and its two stages.
	VkPipelineCreationFeedback pipelineFB, stageFB[2];
	VkPipelineCreationFeedbackCreateInfo feedback = {VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};
	feedback.pPipelineCreationFeedback = &pipelineFB;
	feedback.pipelineStageCreationFeedbackCount = 2;
	feedback.pPipelineStageCreationFeedbacks = stageFB;
	o.feedback = &feedback;
	const VkPipelineCreationFeedbackFlags valid = VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT,
		hit = VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT;
	auto stagesHave = [&](VkPipelineCreationFeedbackFlags flags, VkPipelineCreationFeedbackFlags mask) {
		printf("      feedback: pipeline %#x, stages %#x %#x\n", pipelineFB.flags, stageFB[0].flags, stageFB[1].flags);
		return (stageFB[0].flags & mask) == flags && (stageFB[1].flags & mask) == flags;
	};

	uint32_t compiled = compiles(), converted = conversions();
	o.cache = createCache(data);
	printf("      %u compiles while the cache data is read\n", compiles() - compiled);
	check("reading cache data compiles no shader", o.cache && compiles() == compiled);
	o.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
	check("a stored shader that is not compiled yet: FAIL_ON_PIPELINE_COMPILE_REQUIRED gives VK_PIPELINE_COMPILE_REQUIRED and compiles nothing",
		  createPipeline(o, &pipeline) == VK_PIPELINE_COMPILE_REQUIRED && !pipeline && compiles() == compiled);
	check("and its creation feedback has no bits", pipelineFB.flags == 0 && stagesHave(0, ~0u));
	o.flags = 0;
	compiled = compiles();
	VkResult result = createPipeline(o, &pipeline);
	uint32_t perPipeline = compiles() - compiled;
	check("the first pipeline compiles the stored shaders, converts none, and draws as without a cache",
		  result == VK_SUCCESS && pipeline && perPipeline > 0 && conversions() == converted && render({pipeline}, o) == render({uncached}, o));
	check("and its creation feedback is valid", (pipelineFB.flags & valid) && stagesHave(valid, valid));
	compiled = compiles();
	o.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
	check("once compiled, FAIL_ON_PIPELINE_COMPILE_REQUIRED succeeds", createPipeline(o, &pipeline) == VK_SUCCESS && pipeline && compiles() == compiled);
	check("with valid creation feedback and cache hits", (pipelineFB.flags & valid) && stagesHave(valid | hit, valid | hit));
	o.flags = 0;
	o.feedback = nullptr;

	// A cache whose stored shaders are compiled, merged into another: the copies work and compile at most once there.
	Options m = o;
	m.cache = createCache();
	vkMergePipelineCaches(device, m.cache, 1, &o.cache);
	result = createPipeline(m, &pipeline);
	uint32_t mergedCompiles = compiles() - compiled;
	compiled = compiles();
	check("a merged copy of a compiled shader works, compiles at most once and converts nothing",
		  result == VK_SUCCESS && pipeline && mergedCompiles <= perPipeline && createPipeline(m, &pipeline) == VK_SUCCESS &&
		  compiles() == compiled && conversions() == converted);

	// Threads that create the same pipeline at once from a cache just read.
	o.cache = createCache(data);
	compiled = compiles();
	const int threadCount = 8;
	std::atomic<int> waiting(threadCount), succeeded(0);
	vector<std::thread> threads;
	for (int i = 0; i < threadCount; i++) {
		threads.emplace_back([&] {
			VkPipeline p;
			for (waiting--; waiting > 0; ) {}
			succeeded += createPipeline(o, &p) == VK_SUCCESS && p;
		});
	}
	for (auto& t : threads) { t.join(); }
	printf("      %u compiles for one pipeline, %u for %d threads\n", perPipeline, compiles() - compiled, threadCount);
	check("concurrent pipelines from stored shaders all succeed and compile each shader once",
		  succeeded == threadCount && compiles() - compiled == perPipeline);

	VkPipelineCache unused = createCache(data), merged = createCache();
	vector<uint8_t> saved = cacheData(unused);
	check("a cache read and not used writes data of the same size", saved.size() == data.size());
	check("merging a cache read and not used succeeds", vkMergePipelineCaches(device, merged, 1, &unused) == VK_SUCCESS);
	vector<uint8_t> mergedData = cacheData(merged);
	check("the merged cache writes data of the same size", mergedData.size() == data.size());
	check("data written", writeFile(string(path) + ".saved", saved) && writeFile(string(path) + ".merged", mergedData));
	m.cache = merged;
	compiled = compiles();
	check("a merged copy of a shader that is not compiled yet compiles there once, converts nothing, and draws as without a cache",
		  createPipeline(m, &pipeline) == VK_SUCCESS && pipeline && compiles() - compiled == perPipeline && conversions() == converted &&
		  render({pipeline}, m) == render({uncached}, m));
}

// A stored shader that fails to compile fails its pipeline once, and the other pipelines of the cache still work. Needs
// cache data that is not compressed, so that the MSL of one shader can be broken.
static void checkDeferredCompileFailure() {
	Options a, b;
	a.vs = b.vs = colorVS;
	a.fs = colorFS;
	b.fs = store('f');
	a.formats = b.formats = {RGBA8};
	VkPipeline pipeline, uncached;
	a.cache = createCache();
	createPipeline(a, &pipeline);
	auto shadersOfA = shadersIn(cacheData(a.cache));
	b.cache = a.cache;
	createPipeline(b, &pipeline);
	vector<uint8_t> data = cacheData(a.cache);
	string text(data.begin(), data.end());
	int broken = 0;
	for (auto& msl : shadersIn(data)) {
		if (shadersOfA.count(msl)) { continue; }
		size_t at = text.find(msl);
		data[at + string("#include <metal_stdli").size()] = 'x';	// <metal_stdlix> does not exist
		broken++;
	}
	check("the MSL of pipeline B alone is broken", broken > 0 && broken < int(shadersIn(data).size()));

	createPipeline(a, &uncached);
	a.cache = b.cache = createCache(data);
	uint32_t compiled = compiles(), converted = conversions();
	VkPipelineCreationFeedback pipelineFB, stageFB[2];
	VkPipelineCreationFeedbackCreateInfo feedback = {VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};
	feedback.pPipelineCreationFeedback = &pipelineFB;
	feedback.pipelineStageCreationFeedbackCount = 2;
	feedback.pPipelineStageCreationFeedbacks = stageFB;
	b.feedback = &feedback;
	check("a stored shader that fails to compile fails its pipeline", createPipeline(b, &pipeline) != VK_SUCCESS && !pipeline && compiles() > compiled);
	uint32_t perFailure = compiles() - compiled;
	printf("      feedback: pipeline %#x, stages %#x %#x\n", pipelineFB.flags, stageFB[0].flags, stageFB[1].flags);
	check("and its creation feedback has no bits for the pipeline and the failed stage", pipelineFB.flags == 0 && stageFB[1].flags == 0);
	b.feedback = nullptr;
	compiled = compiles();
	check("and is not compiled again", createPipeline(b, &pipeline) != VK_SUCCESS && !pipeline && compiles() == compiled && conversions() == converted);

	// The same from threads that create the pipeline at once, from the cache data read again.
	b.cache = createCache(data);
	compiled = compiles();
	std::atomic<int> waiting(8), failed(0);
	vector<std::thread> threads;
	for (int i = 0; i < 8; i++) {
		threads.emplace_back([&] {
			VkPipeline p;
			for (waiting--; waiting > 0; ) {}
			failed += createPipeline(b, &p) != VK_SUCCESS && !p;
		});
	}
	for (auto& t : threads) { t.join(); }
	check("on 8 threads at once, it fails every pipeline and compiles once", failed == 8 && compiles() - compiled == perFailure && conversions() == converted);
	check("another pipeline from the same cache still works",
		  a.cache && createPipeline(a, &pipeline) == VK_SUCCESS && pipeline && conversions() == converted && render({pipeline}, a) == render({uncached}, a));
}

// Creates the pipelines on threads that take them in turn, and returns how many succeeded.
static int createOnThreads(vector<Options>& pipelines, vector<VkPipeline>& created, int threadCount) {
	std::atomic<int> waiting(threadCount), next(0), succeeded(0);
	vector<std::thread> threads;
	created.assign(pipelines.size(), VK_NULL_HANDLE);
	for (int t = 0; t < threadCount; t++) {
		threads.emplace_back([&] {
			for (waiting--; waiting > 0; ) {}
			for (int i; (i = next++) < int(pipelines.size()); ) { succeeded += createPipeline(pipelines[i], &created[i]) == VK_SUCCESS && created[i]; }
		});
	}
	for (auto& t : threads) { t.join(); }
	return succeeded;
}

// 0207: stored shaders that pipelines on several threads use for the first time compile at the same time, each once, and
// draw as without a cache. Before, each compiled under the lock of the cache, one at a time. run.sh gives this an empty
// Metal shader cache, so every compile is cold. The sum of the compile times over the time that they took together is
// the mean number of compiles at once: at most 1 when they run one at a time.
static void checkParallelCompile(const char* path) {
	vector<uint8_t> data = readFile(path);
	vector<Options> pipelines = distinctPipelines();
	std::map<string, VkShaderModule> modules;
	for (auto& o : pipelines) {
		if ( !modules[o.vs] ) { modules[o.vs] = shader(o.vs); }
		modules[o.fs] = shader(o.fs);
		o.modules = &modules;
	}
	VkPipelineCache cache = createCache(data);
	for (auto& o : pipelines) { o.cache = cache; }
	vector<VkPipeline> created;
	uint32_t compiled = compiles(), converted = conversions();
	double compileStart = compileTime();
	auto start = std::chrono::steady_clock::now();
	int succeeded = createOnThreads(pipelines, created, 8);
	double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	double atOnce = (compileTime() - compileStart) / wall;
	printf("      %u compiles for %zu pipelines, %.0f ms of compiles in %.0f ms: %.2f at once\n",
		   compiles() - compiled, pipelines.size(), compileTime() - compileStart, wall, atOnce);
	check("pipelines on 8 threads from stored shaders all succeed, compile each shader once and convert none",
		  succeeded == int(pipelines.size()) && compiles() - compiled == pipelines.size() + 1 && conversions() == converted);
	check("their compiles run at the same time", atOnce > 1.5);

	bool same = true;
	for (size_t i = 0; i < pipelines.size(); i++) {
		Options o = pipelines[i];
		o.cache = VK_NULL_HANDLE;
		VkPipeline uncached;
		same = same && createPipeline(o, &uncached) == VK_SUCCESS && render({created[i]}, o) == render({uncached}, o);
	}
	check("and each draws as without a cache", same);

	vector<uint8_t> saved = cacheData(cache);
	VkPipelineCache reread = createCache(saved);
	for (auto& o : pipelines) { o.cache = reread; }
	converted = conversions();
	check("the cache, saved after that, writes data of the same size, from which every pipeline is created without a conversion",
		  saved.size() == data.size() && createOnThreads(pipelines, created, 8) == int(pipelines.size()) && conversions() == converted);

	// Copies merged from a cache that is not used compile on threads.
	VkPipelineCache source = createCache(data), merged = createCache();
	vkMergePipelineCaches(device, merged, 1, &source);
	for (auto& o : pipelines) { o.cache = merged; }
	compiled = compiles();
	succeeded = createOnThreads(pipelines, created, 8);
	check("merged copies compile on 8 threads, each once",
		  succeeded == int(pipelines.size()) && compiles() - compiled == pipelines.size() + 1 && conversions() == converted);
	vkDestroyPipelineCache(device, cache, nullptr);
	vkDestroyPipelineCache(device, reread, nullptr);
	vkDestroyPipelineCache(device, merged, nullptr);	// run.sh runs this with MallocScribble
}

// 0207: a stored library specialized with macros, as SPIRV-Cross does for a specialization constant that sizes an array.
// Threads that ask for one variant at once compile it once, under the lock of the library; each variant draws its own
// value; a merged copy works after its source cache is destroyed.
static void checkMacroVariants() {
	Options o;
	o.vs = plainVS;
	o.fs = fragment('f', "%o", outDecoration + "OpDecorate %len SpecId 7\n", outVariable + "%len = OpSpecConstant %u 4\n%arr = OpTypeArray %f4 %len\n"
		"%pa = OpTypePointer Private %arr\n%pe = OpTypePointer Private %f4\n%storage = OpVariable %pa Private\n",
		"%lenf = OpConvertUToF %f %len\n%v = OpCompositeConstruct %f4 %lenf %lenf %lenf %lenf\n%e = OpAccessChain %pe %storage %u_0\n"
		"OpStore %e %v\n%r = OpLoad %f4 %e\nOpStore %o %r\n");
	o.formats = {RGBA_F};
	std::map<string, VkShaderModule> modules = {{o.vs, shader(o.vs)}, {o.fs, shader(o.fs)}};
	o.modules = &modules;
	VkSpecializationMapEntry entry = {7, 0, 4};
	uint32_t values[] = {4, 8, 12};
	VkSpecializationInfo specs[3];
	for (int i = 0; i < 3; i++) { specs[i] = {1, &entry, 4, &values[i]}; }
	o.specialization = &specs[0];
	o.cache = createCache();
	VkPipeline pipeline;
	uint32_t compiled = compiles();
	check("a specialization constant that sizes an array compiles a macro variant", createPipeline(o, &pipeline) == VK_SUCCESS && compiles() - compiled == 3);
	vector<uint8_t> data = cacheData(o.cache);
	uint32_t converted = conversions();

	// Creates 8 pipelines on 8 threads, with specs[a] and specs[b] in turn, and checks compiles and pixels.
	auto batch = [&](const string& name, int a, int b, uint32_t expected) {
		vector<Options> requests(8, o);
		for (int i = 0; i < 8; i++) { requests[i].specialization = &specs[i % 2 ? b : a]; }
		vector<VkPipeline> created;
		compiled = compiles();
		int succeeded = createOnThreads(requests, created, 8);
		printf("      %s: %u compiles\n", name.c_str(), compiles() - compiled);
		bool pixels = succeeded == 8;
		for (int i = 0; i < 8 && pixels; i++) {
			vector<float> want(size * size * 4, float(values[i % 2 ? b : a]));
			auto got = render({created[i]}, requests[i]);
			pixels = got.size() == 1 && got[0].size() == want.size() * 4 && memcmp(got[0].data(), want.data(), got[0].size()) == 0;
		}
		check(name + ": all created, " + std::to_string(expected) + " compiles, no conversion, each draws its value",
			  pixels && compiles() - compiled == expected && conversions() == converted);
	};
	o.cache = createCache(data);
	batch("one variant of a stored library on 8 threads", 0, 0, 3);	// vertex, fragment, variant
	batch("two new variants on 8 threads", 1, 2, 2);
	VkPipelineCache source = o.cache;
	o.cache = createCache();
	vkMergePipelineCaches(device, o.cache, 1, &source);
	vkDestroyPipelineCache(device, source, nullptr);
	batch("merged copy, its source cache destroyed", 0, 0, 3);
}

// Cache data read and never used, then the cache and the device destroyed. run.sh runs this with MallocPreScribble, so
// that a pointer a library leaves uninitialized is not zero. ponytail: that catches it on x86_64 only; on arm64 the
// pattern 0xAA... is a tagged Objective-C pointer, which release ignores.
static void checkDestroyUnused(const char* path) {
	VkPipelineCache cache = createCache(readFile(path));
	vkDestroyPipelineCache(device, cache, nullptr);
	vkDestroyDevice(device, nullptr);
	check("a cache read and never used, and its device, are destroyed", cache != VK_NULL_HANDLE);
}

static void checkNullPipelines() {
	Options o;
	o.vs = colorVS;
	o.fs = colorFS;
	o.formats = {RGBA8};
	VkPipeline valid;
	createPipeline(o, &valid);
	auto want = render({valid}, o), clear = render({}, o);
	check("null pipeline", render({VK_NULL_HANDLE}, o, Draws::AllAndDispatches) == clear && want != clear);
	check("null pipeline after a valid one", render({valid, VK_NULL_HANDLE}, o, Draws::AllAndDispatches) == want);
	check("null pipeline before a valid one", render({VK_NULL_HANDLE, valid}, o, Draws::AllAndDispatches) == want);
	// 0210: each of the 4 draw and 2 dispatch commands, each recorded 3 times, is logged once.
	printf("      %d skip warnings\n", skips);
	check("each skipped command is logged once", skips == 6);
}

static void checkAlternatingDraws() {
	// With a described attribute, the missing one reads its bytes only with 0113 on; with the zeros of 0110 both draw alike.
	const bool fromBuffer = attributesFromBuffer();
	for (bool attribute : {true, false}) {
		Options o;
		o.vs = attribute ? readAttributeVS : colorVS;
		o.fs = colorFS;
		o.formats = {RGBA_F};
		o.attribute = attribute;
		VkPipeline valid, corrected;
		createPipeline(o, &valid);
		o.vs = missingAttributeVS;
		createPipeline(o, &corrected);
		auto first = render({valid}, o), second = render({corrected}, o);
		check(string("missing vertex attribute, in turn with a valid pipeline, ") + (!attribute ? "zero" : fromBuffer ? "from the vertex buffer" : "zero beside a vertex buffer"),
			  corrected && (first != second) == (!attribute || fromBuffer) && render({valid, corrected, valid, corrected}, o, Draws::All) == second &&
			  render({corrected, valid, corrected, valid}, o, Draws::All) == first);
	}
}

static VkBool32 countRetries(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
	retries += data->pMessage && strstr(data->pMessage, "Compiling the pipeline again") != nullptr;
	skips += data->pMessage && strstr(data->pMessage, "is skipped because no valid pipeline is bound") != nullptr;
	return VK_FALSE;
}

static bool initVulkan(const char* dylib) {
	// A Metal shader cache of the test's own, which must be set before Metal creates a device.
	if (const char* dir = getenv("PROBE_METAL_SHADER_CACHE")) {
		dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_NOW);
		auto setPath = (void (*)(CFStringRef))dlsym(RTLD_DEFAULT, "MTLSetShaderCachePath");
		if ( !setPath ) { return false; }
		CFStringRef path = CFStringCreateWithCString(nullptr, dir, kCFStringEncodingUTF8);
		setPath(path);
		CFRelease(path);
	}
	setenv("MVK_CONFIG_PERFORMANCE_TRACKING", "1", 0);	// For the counters of compiles and conversions
	void* lib = dlopen(dylib, RTLD_NOW);
	if ( !lib ) {
		puts(dlerror());
		return false;
	}
	auto getProc = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
	getStats = (decltype(getStats))dlsym(lib, "vkGetPerformanceStatisticsMVK");
	if ( !getStats ) { return false; }
	const char* extension = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
	VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
	app.apiVersion = VK_API_VERSION_1_3;
	VkInstanceCreateInfo instanceInfo = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	instanceInfo.pApplicationInfo = &app;
	instanceInfo.enabledExtensionCount = 1;
	instanceInfo.ppEnabledExtensionNames = &extension;
	if (((PFN_vkCreateInstance)getProc(nullptr, "vkCreateInstance"))(&instanceInfo, nullptr, &instance)) { return false; }
	uint32_t count = 1;
	((PFN_vkEnumeratePhysicalDevices)getProc(instance, "vkEnumeratePhysicalDevices"))(instance, &count, &physicalDevice);
	if ( !count ) { return false; }

	float priority = 1;
	VkDeviceQueueCreateInfo queueInfo = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
	queueInfo.queueCount = 1;
	queueInfo.pQueuePriorities = &priority;
	VkPhysicalDeviceVulkan13Features features13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
	features13.dynamicRendering = features13.pipelineCreationCacheControl = VK_TRUE;
	VkPhysicalDeviceFeatures features = {};
	features.dualSrcBlend = features.tessellationShader = VK_TRUE;
	VkDeviceCreateInfo deviceInfo = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	deviceInfo.pNext = &features13;
	deviceInfo.pEnabledFeatures = &features;
	deviceInfo.queueCreateInfoCount = 1;
	deviceInfo.pQueueCreateInfos = &queueInfo;
	if (((PFN_vkCreateDevice)getProc(instance, "vkCreateDevice"))(physicalDevice, &deviceInfo, nullptr, &device)) { return false; }
#define LOAD(name) name = (PFN_##name)getProc(instance, #name);
	FUNCTIONS(LOAD)

	VkDebugUtilsMessengerCreateInfoEXT messenger = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
	messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
	messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
	messenger.pfnUserCallback = countRetries;
	VkDebugUtilsMessengerEXT handle;
	vkCreateDebugUtilsMessengerEXT(instance, &messenger, nullptr, &handle);
	vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);
	vkGetDeviceQueue(device, 0, 0, &queue);
	VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	vkCreateCommandPool(device, &pool, nullptr, &commandPool);
	VkPipelineLayoutCreateInfo layoutInfo = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
	return vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) == VK_SUCCESS;
}

int main(int argc, char** argv) {
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc < 3 || !initVulkan(argv[1])) {
		puts("FAIL  no Vulkan device");
		return 2;
	}
	initShaders();
	string mode = argv[2];
	if (mode == "draw" || mode == "off") {
		for (auto& c : cases()) { checkCase(c, mode == "off"); }
		if (mode == "draw") {
			checkSubpasses();
			checkAlternatingDraws();
		}
	} else if (mode == "null") {
		checkNullPipelines();
	} else if (mode == "write" && argc > 3) {
		checkCacheWrite(argv[3]);
	} else if (mode == "read" && argc > 3) {
		checkCacheRead(readFile(argv[3]));
	} else if (mode == "defer" && argc > 3) {
		checkDeferredCompile(argv[3]);
	} else if (mode == "destroy" && argc > 3) {
		checkDestroyUnused(argv[3]);
	} else if (mode == "macro") {
		checkMacroVariants();
	} else if (mode == "parallel" && argc > 3) {
		checkParallelCompile(argv[3]);
	} else if (mode == "identity" && argc > 3) {
		checkCacheIdentity(argv[3]);
	} else if (mode == "dump" && argc > 3) {
		// For the manual cross-build check of MAINTENANCE.md: writes the cache data of every pipeline of the draw cases that
		// is created, each in a cache of its own, to <dir>/<case>-opt.bin and <dir>/<case>-ref.bin. Compare two builds with cmp.
		int i = 0;
		for (auto& c : cases()) {
			for (int r = 0; r < 2; r++) {
				Options o = r ? c.reference : c.options;
				if (o.vs.empty()) { continue; }
				o.cache = createCache();
				VkPipeline p;
				if (createPipeline(o, &p) == VK_SUCCESS && p) {
					writeFile(string(argv[3]) + "/" + std::to_string(i) + (r ? "-ref" : "-opt") + ".bin", cacheData(o.cache));
				}
			}
			i++;
		}
	} else if (mode == "fail") {
		checkDeferredCompileFailure();
	} else {
		puts("FAIL  unknown mode");
		return 2;
	}
	return failures != 0;
}
