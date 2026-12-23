#pragma once
// UI の文書 (RmlUi) のデータモデルに渡すもののための部品
#include <RmlUi/Core/DataModelHandle.h>

namespace tmg::ui {

// 並び (std::vector) の登録。RmlUi の RegisterArray との違いは、範囲の外を聞かれたら空の値を返すこと。
// 並びが短くなったとき、消える行 (data-for で作った要素) の結び付きも、消える前に 1 回更新されることがあり、RegisterArray だと警告が出るため
template <class List>
class ListDefinition final : public Rml::VariableDefinition {
public:
	explicit ListDefinition(Rml::VariableDefinition* item) : VariableDefinition(Rml::DataVariableType::Array), item_(item) {}
	int Size(void* list) override { return (int)static_cast<List*>(list)->size(); }
	Rml::DataVariable Child(void* list, const Rml::DataAddressEntry& address) override {
		List& items = *static_cast<List*>(list);
		if (address.index < 0) { return address.name == "size" ? Rml::MakeLiteralIntVariable((int)items.size()) : Rml::DataVariable(); }
		if (address.index < (int)items.size()) { return Rml::DataVariable(item_, &items[(size_t)address.index]); }
		empty_ = {};
		return Rml::DataVariable(item_, &empty_);
	}

private:
	Rml::VariableDefinition* item_;
	typename List::value_type empty_{};
};

// (並びの中身がクラスなら、先に RegisterStruct で登録しておく)
template <class List>
void RegisterList(Rml::DataModelConstructor& data) {
	Rml::VariableDefinition* item = data.GetDataTypeRegister()->template GetDefinition<typename List::value_type>();
	data.RegisterCustomDataVariableDefinition<List>(Rml::MakeUnique<ListDefinition<List>>(item));
}

} // namespace tmg::ui
